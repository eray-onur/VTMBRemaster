#include "openbl/render/character_renderer.hpp"
#include "openbl/render/face_shadow.hpp"
#include "openbl/render/flash_shadow.hpp"
#include "openbl/render/hair_parts.hpp"
#include "openbl/render/mesh_util.hpp"
#include "openbl/render/projection.hpp"

#include "openbl/anim/flex.hpp"
#include "openbl/core/jobs.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/mesh_decal.hpp"
#include "openbl/formats/vtx.hpp"

#include "model_materials.hpp"
#include "openbl/formats/draw_order.hpp"
#include "openbl_shadow_ps.h"
#include "openbl_shadow_model_vs.h"
#include "openbl_shadow_skinned_vs.h"
#include "openbl_shadow_vs.h"
#include "openbl_skinned_lod_ps.h"
#include "openbl_skinned_ps.h"
#include "openbl_skinned_vs.h"

#include <algorithm>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <limits>
#include <sstream>
#include <unordered_set>

namespace openbl::render {

namespace {

struct Vertex {
    float position[3];
    float uv[2];
    float normal[3];
    std::uint16_t bones[4];
    std::uint8_t weights[4];
    float flex_slot; // Index of this vertex's flex offset, or -1 if no flex moves it.
    // Cloth: ±(particle slot + 1), negative where the vertex faces against its
    // particle's normal (the back of double-sided cards); 0: skinned.
    float cloth;
    float tangent[4]; // Texture u axis, handedness (for $bumpmap); zero if the model has none.
};
static_assert(sizeof(Vertex) == 68);

struct PushConstants {
    float mvp[16];
    float alpha_ref;
    std::uint32_t flags;
    std::uint32_t params_row; // Shader-data element where this mesh's material params start.
    std::uint32_t flex_base;  // Shader-data element of flex slot 0; 0 when no flex is active.
    float model_z[4];         // World z row of the model transform (water fog).
    std::uint32_t cloth_base;  // Shader-data element of cloth particle 0's position; 0: no cloth.
    std::uint32_t cloth_count; // Particles; their normals follow the positions.
    std::uint32_t envmap_block; // Shader-data element of the eye, then the model-to-world rows; 0: none.
    std::uint32_t lights_block; // Shader-data element of the two local lights (8 float4); 0: none.
    float overlay[4];           // kOverlay: the colour drawn.
};
static_assert(sizeof(PushConstants) == 128);

} // namespace

namespace {

// a x b for 3x4 affine matrices.
formats::MdlMatrix concat(const formats::MdlMatrix& a, const formats::MdlMatrix& b) {
    formats::MdlMatrix out{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + (c == 3 ? a[r][3] : 0.0f);
        }
    }
    return out;
}

// The inverse of a rotation and translation.
formats::MdlMatrix invert(const formats::MdlMatrix& m) {
    formats::MdlMatrix out{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            out[r][c] = m[c][r];
        }
        out[r][3] = -(m[0][r] * m[0][3] + m[1][r] * m[1][3] + m[2][r] * m[2][3]);
    }
    return out;
}

// A column-major 4x4 transform as 3x4 rows.
formats::MdlMatrix rows_of(const std::array<float, 16>& t) {
    return {{{t[0], t[4], t[8], t[12]}, {t[1], t[5], t[9], t[13]}, {t[2], t[6], t[10], t[14]}}};
}

} // namespace

std::optional<std::vector<formats::MdlMatrix>> CharacterRenderer::bone_pose(std::int32_t entity) const {
    const Instance* found = instance_of(entity);
    if (!found || !found->posed) {
        return std::nullopt;
    }
    // A bone in the model: its skinning matrix after its bind pose (the
    // inverse of pose_to_bone); then into the world.
    const Instance& inst = *found;
    const auto& bones = inst.model->mdl->bones;
    const formats::MdlMatrix to_world = rows_of(inst.transform);
    std::vector<formats::MdlMatrix> out(bones.size());
    for (std::size_t b = 0; b < bones.size() && b < inst.skinning.size(); ++b) {
        out[b] = concat(to_world, concat(inst.skinning[b], invert(bones[b].pose_to_bone)));
    }
    return out;
}

void CharacterRenderer::set_weapon(std::int32_t entity, const std::string& path) {
    std::optional<std::size_t> owner;
    for (std::size_t i = 0; i < instances_.size(); ++i) {
        if (instances_[i].entity == entity && !instances_[i].owner) {
            owner = i;
        }
    }
    attach_weapon(owner, path);
}

void CharacterRenderer::set_player_weapon(const std::string& path) {
    player_weapon_ = path;
    attach_weapon(player_ ? std::optional<std::size_t>(player_->instance) : std::nullopt, path);
}

void CharacterRenderer::set_overlay(std::int32_t entity, const std::optional<Overlay>& overlay) {
    if (entity == kPlayerBody) {
        if (player_) {
            instances_[player_->instance].overlay = overlay;
        }
        return;
    }
    for (Instance& inst : instances_) {
        if (inst.entity == entity && !inst.owner) {
            inst.overlay = overlay;
        }
    }
}

void CharacterRenderer::set_throb(std::int32_t entity, std::optional<float> start) {
    for (Instance& inst : instances_) {
        if (inst.entity == entity && !inst.owner) {
            inst.throb_start = start;
            if (!start) {
                inst.throb.reset();
            }
        }
    }
}

void CharacterRenderer::set_trail(std::int32_t entity, int count, float interval) {
    if (const Instance* found = instance_of(entity)) {
        Instance& inst = instances_[static_cast<std::size_t>(found - instances_.data())];
        inst.trail = std::max(count, 0);
        inst.trail_interval = interval;
    }
}

void CharacterRenderer::keep_past(Instance& inst, float time) {
    if (inst.trail <= 0 || !inst.posed || inst.hidden || inst.burn_start || !inst.ragdoll.empty()) {
        inst.past.clear();
        return;
    }
    if (!inst.past.empty()) {
        // Not across half a second unseen, a jump elsewhere or a change of model.
        const Instance::PastPose& last = inst.past.back();
        const float dx = inst.transform[12] - last.transform[12], dy = inst.transform[13] - last.transform[13],
                    dz = inst.transform[14] - last.transform[14];
        if (time <= last.time || time - last.time >= 0.5f || dx * dx + dy * dy + dz * dz > 128.0f * 128.0f ||
            last.skinning.size() != inst.skinning.size()) {
            if (time == last.time) {
                return;
            }
            inst.past.clear();
        }
    }
    // One older than the oldest copy is kept, to draw that one between two.
    const float oldest = time - static_cast<float>(inst.trail) * inst.trail_interval;
    std::size_t drop = 0;
    while (drop + 1 < inst.past.size() && inst.past[drop + 1].time <= oldest) {
        ++drop;
    }
    inst.past.erase(inst.past.begin(), inst.past.begin() + static_cast<std::ptrdiff_t>(drop));
    inst.past.push_back({time, inst.transform, inst.skinning});
}

void CharacterRenderer::draw_trail(rhi::CommandList& cmd, const Instance& inst) {
    if (inst.trail <= 0 || inst.past.size() < 2) {
        return;
    }
    // (Not in the instance itself: the main thread reads its pose meanwhile,
    // Drawn<>::peek.)
    Ghost ghost;
    const float now = inst.past.back().time;
    for (int i = inst.trail; i >= 1; --i) { // The oldest first, the newer over it.
        const float at = now - static_cast<float>(i) * inst.trail_interval;
        std::size_t k = inst.past.size() - 1;
        while (k > 0 && inst.past[k - 1].time > at) {
            --k;
        }
        if (k == 0) {
            continue; // Not that far back yet.
        }
        const Instance::PastPose& a = inst.past[k - 1];
        const Instance::PastPose& b = inst.past[k];
        const float t = std::clamp((at - a.time) / std::max(b.time - a.time, 1e-6f), 0.0f, 1.0f);
        for (std::size_t e = 0; e < 16; ++e) {
            ghost.transform[e] = a.transform[e] + (b.transform[e] - a.transform[e]) * t;
        }
        ghost.skinning = a.skinning;
        for (std::size_t m = 0; m < ghost.skinning.size(); ++m) {
            float* to = reinterpret_cast<float*>(ghost.skinning[m].data());
            const float* from = reinterpret_cast<const float*>(b.skinning[m].data());
            for (std::size_t e = 0; e < 12; ++e) {
                to[e] += (from[e] - to[e]) * t;
            }
        }
        ghost.alpha = inst.alpha * 0.75f * static_cast<float>(inst.trail + 1 - i) / static_cast<float>(inst.trail + 1);
        draw_instance(cmd, pass_view_projection_, pass_settings_, inst, true, false, nullptr, nullptr, nullptr, nullptr,
                      &ghost);
    }
}

void CharacterRenderer::set_shape_change(std::int32_t entity, std::int32_t into, std::optional<float> t) {
    const float at = std::clamp(t.value_or(0.0f), 0.0f, 1.0f);
    // client.dll's blend for render fx 30 and 31 (0x100a17a5, 0x100a17e4):
    // 255 to 0 and 0 to 255 over the change. What they hold follows (update).
    for (Instance& inst : instances_) {
        if (!inst.owner && (inst.entity == entity || inst.entity == into) && inst.entity >= 0) {
            inst.alpha = !t ? 1.0f : inst.entity == entity ? 1.0f - at : at;
        }
    }
    const auto found = std::find_if(shape_changes_.begin(), shape_changes_.end(),
                                    [&](const ShapeChange& c) { return c.from == entity; });
    if (!t) {
        if (found != shape_changes_.end()) {
            shape_changes_.erase(found);
        }
    } else if (found != shape_changes_.end()) {
        *found = {entity, into, at};
    } else {
        shape_changes_.push_back({entity, into, at});
    }
}

void CharacterRenderer::set_material_override(std::int32_t entity, const std::string& material,
                                              std::optional<float> alpha) {
    const RenderMaterial* forced = material.empty() ? nullptr : &materials_.material(material);
    if (forced && (forced->missing || forced->skip)) {
        forced = nullptr;
    }
    if (!forced) {
        alpha.reset();
    }
    if (entity == kPlayerBody) {
        if (player_) {
            instances_[player_->instance].forced = forced;
            instances_[player_->instance].forced_alpha = alpha;
        }
        return;
    }
    for (Instance& inst : instances_) {
        if (inst.entity == entity && !inst.owner) {
            inst.forced = forced;
            inst.forced_alpha = alpha;
        }
    }
}

void CharacterRenderer::set_ornament(std::int32_t entity, const std::string& path) {
    std::optional<std::size_t> owner;
    if (entity == kPlayerBody) {
        if (player_) {
            owner = player_->instance;
        }
    } else {
        for (std::size_t i = 0; i < instances_.size(); ++i) {
            if (instances_[i].entity == entity && !instances_[i].owner) {
                owner = i;
            }
        }
    }
    attach_weapon(owner, path, Instance::Slot::Ornament);
}

void CharacterRenderer::set_burn(std::int32_t entity, float start, const std::string& skeleton) {
    // The instance drawn for it, as the queries find it (instance_of).
    const Instance* drawn = instance_of(entity);
    if (!drawn) {
        return;
    }
    const std::optional<std::size_t> owner = static_cast<std::size_t>(drawn - instances_.data());
    if (!burn_texture_) {
        // The material's $burntexture, also the shader's default.
        burn_texture_ = materials_.texture("materials/effects/burnpeel");
    }
    instances_[*owner].burn_start = start;
    instances_[*owner].burn_fade = 1.0f;
    // What it holds burns with it (the original's weapons drop; an
    // ornament is drawn as the body is).
    for (Instance& inst : instances_) {
        if (inst.owner && *inst.owner == *owner && inst.slot != Instance::Slot::Skeleton) {
            inst.burn_start = start;
        }
    }
    attach_weapon(owner, skeleton, Instance::Slot::Skeleton);
    for (Instance& inst : instances_) {
        if (inst.owner && *inst.owner == *owner && inst.slot == Instance::Slot::Skeleton) {
            inst.burn_start = start + 0.5f; // BurnModel: the skeleton's burn start, curtime + 0.5.
        }
    }
}

CharacterRenderer::Instance* CharacterRenderer::attach_weapon(std::optional<std::size_t> owner, const std::string& path,
                                                              Instance::Slot slot) {
    // The one it holds now goes. The instances are known by their places, so
    // its place stays, free for the next.
    for (Instance& inst : instances_) {
        if (inst.owner && owner && *inst.owner == *owner && inst.slot == slot) {
            Instance gone;
            gone.model = inst.model;
            gone.hidden = true;
            gone.released = true;
            inst = std::move(gone);
        }
    }
    const Model* model = path.empty() || !owner ? nullptr : load_model(formats::normalize_game_path(path));
    if (!model || !instances_[*owner].model || !instances_[*owner].model->mdl) {
        return nullptr;
    }
    const auto& bones = model->mdl->bones;
    const auto& theirs = instances_[*owner].model->mdl->bones;
    Instance inst;
    inst.model = model;
    inst.path = formats::normalize_game_path(path);
    inst.owner = owner;
    inst.slot = slot;
    inst.owner_bone.assign(bones.size(), -1);
    inst.carried.resize(bones.size());
    const auto bind = formats::mdl_bind_transforms(bones);
    for (std::size_t b = 0; b < bones.size(); ++b) {
        for (std::size_t o = 0; o < theirs.size(); ++o) {
            if (formats::iequals(bones[b].name, theirs[o].name)) {
                inst.owner_bone[b] = static_cast<std::int32_t>(o);
                break;
            }
        }
        const std::int32_t parent = bones[b].parent;
        inst.carried[b] = parent >= 0 ? concat(invert(bind[static_cast<std::size_t>(parent)]), bind[b]) : bind[b];
    }
    inst.skinning = formats::mdl_skinning_matrices(bones, bind);
    for (const Mesh& mesh : model->skins[0]) {
        inst.envmapped = inst.envmapped || mesh.material->envmap;
        inst.has_translucent = inst.has_translucent || mesh.material->translucent;
    }
    inst.cubemap = instances_[*owner].cubemap;
    inst.leaves = instances_[*owner].leaves;
    // Given to a body burning to ash (what a dead frenzy's or war form's
    // end hands it), it burns with the body, gone as it is.
    inst.burn_start = instances_[*owner].burn_start;
    inst.hidden = true; // Until its owner is posed.
    // In a free place, after its owner's: update() poses a holder before what
    // it holds. Each weapon drawn, put away or dropped once took a new one,
    // and every frame went over them all for as long as the map ran.
    for (std::size_t i = *owner + 1; i < instances_.size(); ++i) {
        if (instances_[i].released) {
            instances_[i] = std::move(inst);
            return &instances_[i];
        }
    }
    return &instances_.emplace_back(std::move(inst));
}

void CharacterRenderer::set_ragdoll(std::int32_t entity, std::vector<formats::MdlMatrix> bones) {
    if (entity == kPlayerBody) {
        if (player_) {
            instances_[player_->instance].ragdoll = std::move(bones);
        }
        return;
    }
    for (Instance& inst : instances_) {
        if (inst.entity == entity) {
            inst.ragdoll = std::move(bones);
        }
    }
}

const CharacterRenderer::Instance* CharacterRenderer::instance_of(std::int32_t entity) const {
    if (entity == kPlayerBody) {
        return player_ ? &instances_[player_->instance] : nullptr;
    }
    if (entity == kViewModel) {
        return view_ ? &instances_[view_->instance] : nullptr;
    }
    for (const Instance& inst : instances_) {
        if (inst.entity == entity && inst.model && inst.model->mdl) {
            return &inst;
        }
    }
    return nullptr;
}

std::optional<std::size_t> CharacterRenderer::bone_index(const Instance& inst, std::string_view bone) {
    return formats::mdl_bone_named(inst.model->mdl->bones, bone);
}

std::array<float, 3> CharacterRenderer::bone_at(const Instance& inst, std::size_t b) {
    return point_at(inst, b, {0, 0, 0});
}

std::array<float, 3> CharacterRenderer::point_at(const Instance& inst, std::size_t b, const std::array<float, 3>& local) {
    // The point in the mesh's bind pose (the inverse of pose_to_bone, a
    // rotation and translation, applied to it), moved by the bone's skinning
    // matrix, then into the world by the instance's transform (column-major).
    const auto& inv = inst.model->mdl->bones[b].pose_to_bone;
    std::array<float, 3> p{};
    for (int r = 0; r < 3; ++r) {
        // The inverse of a rotation and translation: R^T (x - t).
        p[r] = inv[0][r] * (local[0] - inv[0][3]) + inv[1][r] * (local[1] - inv[1][3]) + inv[2][r] * (local[2] - inv[2][3]);
    }
    if (b < inst.skinning.size()) {
        const auto& m = inst.skinning[b];
        p = {m[0][0] * p[0] + m[0][1] * p[1] + m[0][2] * p[2] + m[0][3],
             m[1][0] * p[0] + m[1][1] * p[1] + m[1][2] * p[2] + m[1][3],
             m[2][0] * p[0] + m[2][1] * p[1] + m[2][2] * p[2] + m[2][3]};
    }
    const auto& t = inst.transform;
    return {t[0] * p[0] + t[4] * p[1] + t[8] * p[2] + t[12], t[1] * p[0] + t[5] * p[1] + t[9] * p[2] + t[13],
            t[2] * p[0] + t[6] * p[1] + t[10] * p[2] + t[14]};
}

const CharacterRenderer::Instance* CharacterRenderer::weapon_of(const Instance& owner) const {
    const auto index = static_cast<std::size_t>(&owner - instances_.data());
    for (const Instance& w : instances_) {
        if (w.owner && *w.owner == index && w.slot == Instance::Slot::Weapon && w.model && w.model->mdl) {
            return &w;
        }
    }
    return nullptr;
}

std::vector<std::int32_t> CharacterRenderer::holders_of(const std::vector<std::string>& paths) const {
    std::vector<std::int32_t> out;
    for (const Instance& w : instances_) {
        if (!w.owner || w.slot != Instance::Slot::Weapon || *w.owner >= instances_.size() ||
            std::find(paths.begin(), paths.end(), w.path) == paths.end()) {
            continue;
        }
        out.push_back(player_ && *w.owner == player_->instance ? kPlayerBody : instances_[*w.owner].entity);
    }
    return out;
}

std::optional<std::array<float, 3>> CharacterRenderer::attachment_position(std::int32_t entity,
                                                                            std::string_view attachment,
                                                                            bool weapon) const {
    const Instance* inst = instance_of(entity);
    if (inst && weapon && entity != kViewModel) {
        inst = weapon_of(*inst);
    }
    if (!inst || !inst->posed) {
        return std::nullopt;
    }
    for (const formats::MdlAttachment& at : inst->model->mdl->attachments) {
        if (formats::iequals(at.name, attachment) && at.bone >= 0 &&
            static_cast<std::size_t>(at.bone) < inst->model->mdl->bones.size()) {
            return point_at(*inst, static_cast<std::size_t>(at.bone), {at.local[0][3], at.local[1][3], at.local[2][3]});
        }
    }
    return std::nullopt;
}

bool CharacterRenderer::add_decal(std::int32_t entity, const std::string& material, const formats::Vec3& origin,
                                  float scale, std::uint64_t key) {
    auto* inst = const_cast<Instance*>(instance_of(entity));
    if (!inst || !inst->posed || inst->model->cpu_vertices.empty() || inst->model->decal_indices.empty()) {
        return false;
    }
    const RenderMaterial& mat = materials_.material(material);
    if (mat.missing || mat.skip || !mat.base) {
        return false;
    }
    // Models use the decal's $modelmaterial variant when it has one.
    const RenderMaterial& draw_mat = mat.model_material.empty() ? mat : materials_.material(mat.model_material);
    if (draw_mat.missing || !draw_mat.base) {
        return false;
    }
    // The triangles of the models its body value shows: StudioRender's
    // AddDecal (0x2c016920) projects onto the models of each body part the
    // body picks (0x2c014980).
    const Model& model = *inst->model;
    std::vector<std::uint32_t> shown;
    std::vector<std::array<std::int32_t, 2>> shown_parts;
    shown.reserve(model.decal_indices.size());
    for (std::size_t t = 0; t + 2 < model.decal_indices.size(); t += 3) {
        const std::array<std::int32_t, 2> part =
            t / 3 < model.decal_parts.size() ? model.decal_parts[t / 3] : std::array<std::int32_t, 2>{0, 0};
        if (model.shows(part[0], part[1], inst->body)) {
            shown.insert(shown.end(), model.decal_indices.begin() + static_cast<std::ptrdiff_t>(t),
                         model.decal_indices.begin() + static_cast<std::ptrdiff_t>(t + 3));
            shown_parts.push_back(part);
        }
    }
    if (shown.empty()) {
        return false;
    }
    const auto* bind = reinterpret_cast<const Vertex*>(inst->model->cpu_vertices.data());
    const std::size_t count = inst->model->cpu_vertices.size() / sizeof(Vertex);
    // The mesh as posed now, in model space.
    std::vector<formats::Vec3> posed(count);
    for (std::size_t v = 0; v < count; ++v) {
        const Vertex& b = bind[v];
        formats::Vec3 out{};
        for (std::size_t k = 0; k < 4; ++k) {
            if (b.weights[k] == 0 || b.bones[k] >= inst->skinning.size()) {
                continue;
            }
            const auto& m = inst->skinning[b.bones[k]];
            const float w = static_cast<float>(b.weights[k]) / 255.0f;
            for (std::size_t r = 0; r < 3; ++r) {
                out[r] += w * (m[r][0] * b.position[0] + m[r][1] * b.position[1] + m[r][2] * b.position[2] + m[r][3]);
            }
        }
        posed[v] = out;
    }
    const glm::mat4 world = glm::make_mat4(inst->transform.data());
    const glm::mat4 inv = glm::inverse(world);
    const glm::vec3 local(inv * glm::vec4(origin[0], origin[1], origin[2], 1.0f));
    const glm::vec3 z = glm::normalize(glm::vec3(inv * glm::vec4(0, 0, 1, 0)));
    const glm::vec3 y = glm::normalize(glm::vec3(inv * glm::vec4(0, 1, 0, 0)));
    const auto& size = mat.base->desc();
    const auto projected = formats::project_mesh_decal(
        posed, shown, {local.x, local.y, local.z}, static_cast<float>(size.width) * mat.decal_scale * scale,
        static_cast<float>(size.height) * mat.decal_scale * scale, {z.x, z.y, z.z}, {y.x, y.y, y.z}, 8.0f);
    if (!projected || projected->indices.empty()) {
        return false;
    }
    // Each vertex back in the bind pose, on the triangle it came from,
    // lifted a little along its normal, carried by the bones of that
    // triangle's nearest corner.
    constexpr float kLift = 0.15f;
    std::vector<Vertex> vertices;
    for (std::size_t i = 0; i < projected->positions.size(); ++i) {
        const std::size_t t = projected->source_triangles[i];
        const auto& w = projected->barycentrics[i];
        const Vertex* corner[3] = {&bind[shown[t]], &bind[shown[t + 1]], &bind[shown[t + 2]]};
        Vertex out{};
        out.flex_slot = -1.0f;
        float normal[3] = {};
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t k = 0; k < 3; ++k) {
                out.position[k] += w[c] * corner[c]->position[k];
                normal[k] += w[c] * corner[c]->normal[k];
            }
        }
        const float nl = std::max(std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]), 1e-6f);
        for (std::size_t k = 0; k < 3; ++k) {
            out.normal[k] = normal[k] / nl;
            out.position[k] += out.normal[k] * kLift;
        }
        out.uv[0] = projected->uvs[i][0];
        out.uv[1] = projected->uvs[i][1];
        const std::size_t main = w[0] >= w[1] && w[0] >= w[2] ? 0 : w[1] >= w[2] ? 1 : 2;
        for (std::size_t k = 0; k < 4; ++k) {
            out.bones[k] = corner[main]->bones[k];
            out.weights[k] = corner[main]->weights[k];
        }
        vertices.push_back(out);
    }
    if (inst->decals_model != inst->model) {
        for (BodyDecal& d : inst->decals) {
            retired_decals_.emplace_back(std::move(d), draws_);
        }
        inst->decals.clear();
        inst->decals_model = inst->model;
    }
    // Its triangles grouped by the body part and model each came from, so
    // that a run on a model the body no longer shows is not drawn.
    BodyDecal decal;
    std::vector<std::uint32_t> triangles(projected->indices.size() / 3);
    std::vector<std::array<std::int32_t, 2>> triangle_parts(triangles.size());
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        triangles[i] = static_cast<std::uint32_t>(i);
        triangle_parts[i] = shown_parts[projected->source_triangles[projected->indices[i * 3]] / 3];
    }
    std::stable_sort(triangles.begin(), triangles.end(),
                     [&](std::uint32_t a, std::uint32_t b) { return triangle_parts[a] < triangle_parts[b]; });
    std::vector<std::uint32_t> indices;
    indices.reserve(projected->indices.size());
    for (const std::uint32_t t : triangles) {
        const auto& part = triangle_parts[t];
        if (decal.pieces.empty() || decal.pieces.back().part != part[0] ||
            decal.pieces.back().choice != part[1]) {
            decal.pieces.push_back({part[0], part[1], static_cast<std::uint32_t>(indices.size()), 0});
        }
        indices.insert(indices.end(), projected->indices.begin() + static_cast<std::ptrdiff_t>(t) * 3,
                       projected->indices.begin() + static_cast<std::ptrdiff_t>(t) * 3 + 3);
        decal.pieces.back().count += 3;
    }
    decal.vertices = device_.create_buffer({vertices.size() * sizeof(Vertex), rhi::BufferUsage::Vertex},
                                           std::as_bytes(std::span(vertices)));
    decal.indices = device_.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                          std::as_bytes(std::span(indices)));
    decal.index_count = static_cast<std::uint32_t>(indices.size());
    decal.material = &draw_mat;
    const rhi::Texture* textures[] = {draw_mat.base,     draw_mat.base2 ? draw_mat.base2 : draw_mat.base,
                                      materials_.black_cube(), materials_.white(),
                                      materials_.white(), materials_.white()};
    decal.bind_group = material_group(textures);
    decal.key = key;
    inst->decals.push_back(std::move(decal));
    if (inst->decals.size() > kMaxModelDecals) {
        retired_decals_.emplace_back(std::move(inst->decals.front()), draws_);
        inst->decals.erase(inst->decals.begin());
    }
    return true;
}

void CharacterRenderer::set_panel_model(const std::optional<PanelModel>& panel, float time) {
    if (!panel || panel->model.empty()) {
        panel_.reset();
        return;
    }
    const std::string path = formats::normalize_game_path(panel->model);
    if (!panel_ || panel_->model != path) {
        const Model* model = load_model(path);
        if (!model) {
            panel_.reset();
            return;
        }
        PanelState state;
        state.model = path;
        state.inst.model = model;
        state.inst.player.emplace(model->mdl->bones);
        state.inst.skinning = formats::mdl_skinning_matrices(
            model->mdl->bones, formats::mdl_bind_transforms(model->mdl->bones));
        state.inst.posed = true;
        panel_ = std::move(state);
    }
    PanelState& state = *panel_;
    Instance& inst = state.inst;
    inst.skin = std::min(panel->skin, inst.model->skins.size() - 1);
    inst.body = panel->body;
    const auto& meshes = inst.model->skins[inst.skin];
    inst.has_translucent = std::any_of(meshes.begin(), meshes.end(), [](const Mesh& m) { return m.material->translucent; });
    // Its activity, begun again each time it ends (SetSequence by activity,
    // 0x1018bc30), a sequence of it picked by weight each time (the
    // Gangrel's three charsheet fidgets: crouched head down, looking up,
    // sniffing).
    const auto play = [&]() {
        const auto found = library_.find_sequences(state.model, [&](const formats::MdlSequence& s) {
            return panel->sequence ? s.label == *panel->sequence : formats::iequals(s.activity_name, panel->activity);
        });
        if (panel->sequence && (found.empty() || state.sequence != panel->sequence)) {
            inst.player.emplace(inst.model->mdl->bones); // At once, with no blend from the last.
        }
        if (found.empty()) {
            return;
        }
        std::vector<int> weights;
        for (const auto& ref : found) {
            weights.push_back(ref.file->sequences[ref.sequence].activity_weight);
        }
        const auto& pick = found[panel->sequence ? 0 : anim::pick_weighted(weights, inst.idle_seed)];
        inst.player->play(pick.file, pick.sequence, time);
    };
    if (state.activity != panel->activity || state.sequence != panel->sequence) {
        play();
        state.activity = panel->activity;
        state.sequence = panel->sequence;
        state.last_cycle = 0;
    } else if (inst.player->current()) {
        const float cycle = inst.player->cycle(time);
        if (cycle >= 1.0f || cycle < state.last_cycle) {
            play();
            state.last_cycle = 0;
        } else {
            state.last_cycle = cycle;
        }
    }
    const glm::mat4 m = glm::rotate(glm::mat4(1.0f), glm::radians(panel->yaw), glm::vec3(0, 0, 1));
    std::memcpy(inst.transform.data(), glm::value_ptr(m), sizeof(inst.transform));
    inst.map_transform = inst.transform;
    try {
        const auto& bones = inst.model->mdl->bones;
        std::vector<formats::MdlMatrix> world = formats::mdl_world_transforms(bones, inst.player->pose(time));
        pose_chains(inst, world, time);
        inst.skinning = formats::mdl_skinning_matrices(bones, world);
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "panel animation: %s\n", e.what());
    }
}

std::optional<std::array<formats::Vec3, 2>> CharacterRenderer::panel_bounds() const {
    if (!panel_) {
        return std::nullopt;
    }
    const auto& mdl = *panel_->inst.model->mdl;
    const bool no_view = mdl.view_min == std::array<float, 3>{} && mdl.view_max == std::array<float, 3>{};
    std::array<float, 3> lo = no_view ? mdl.hull_min : mdl.view_min, hi = no_view ? mdl.hull_max : mdl.view_max;
    if (panel_->inst.player) {
        if (const auto current = panel_->inst.player->current();
            current && current->file && current->sequence < current->file->sequences.size()) {
            const auto& seq = current->file->sequences[current->sequence];
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], seq.bbmin[k]);
                hi[k] = std::max(hi[k], seq.bbmax[k]);
            }
        }
    }
    return std::array<formats::Vec3, 2>{formats::Vec3{lo[0], lo[1], lo[2]}, formats::Vec3{hi[0], hi[1], hi[2]}};
}

void CharacterRenderer::draw_panel(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                   const ModelLighting& lighting, const CharacterDrawSettings& settings) {
    if (!panel_) {
        return;
    }
    panel_->inst.lighting = lighting;
    panel_->inst.lit_world = false; // (Along the panel's model, as it is given.)
    show_lighting(panel_->inst);
    draw_instance(cmd, view_projection, settings, panel_->inst, false);
    draw_instance(cmd, view_projection, settings, panel_->inst, true);
}

void CharacterRenderer::set_decal_opacity(std::uint64_t key, float opacity) {
    if (key == 0) {
        return;
    }
    opacity = std::clamp(opacity, 0.0f, 1.0f);
    const auto apply = [&](Instance& inst) {
        for (auto it = inst.decals.begin(); it != inst.decals.end();) {
            if (it->key != key) {
                ++it;
            } else if (opacity <= 0.0f) {
                retired_decals_.emplace_back(std::move(*it), draws_);
                it = inst.decals.erase(it);
            } else {
                it->opacity = opacity;
                ++it;
            }
        }
    };
    for (Instance& inst : instances_) {
        apply(inst);
    }
}

float CharacterRenderer::skin_wetness(std::int32_t entity) const {
    const Instance* inst = instance_of(entity);
    return inst ? inst->wet.skin : 0.0f;
}

std::size_t CharacterRenderer::decal_count(std::int32_t entity) const {
    const Instance* inst = instance_of(entity);
    return inst && inst->decals_model == inst->model ? inst->decals.size() : 0;
}

std::optional<CharacterRenderer::AttachmentFrame> CharacterRenderer::attachment_frame(std::int32_t entity,
                                                                                        std::size_t number,
                                                                                        bool weapon) const {
    const Instance* inst = instance_of(entity);
    if (inst && weapon && entity != kViewModel) {
        inst = weapon_of(*inst);
    }
    if (!inst || number == 0) {
        return std::nullopt;
    }
    return frame_of(*inst, number - 1);
}

std::optional<CharacterRenderer::AttachmentFrame> CharacterRenderer::attachment_frame(std::int32_t entity,
                                                                                        std::string_view attachment,
                                                                                        bool weapon) const {
    const Instance* inst = instance_of(entity);
    if (inst && weapon && entity != kViewModel) {
        inst = weapon_of(*inst);
    }
    if (!inst) {
        return std::nullopt;
    }
    const auto& list = inst->model->mdl->attachments;
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (formats::iequals(list[i].name, attachment)) {
            return frame_of(*inst, i);
        }
    }
    return std::nullopt;
}

std::optional<CharacterRenderer::AttachmentFrame> CharacterRenderer::muzzle_frame(std::int32_t entity) const {
    const Instance* inst = instance_of(entity);
    if (!inst) {
        return std::nullopt;
    }
    if (const Instance* weapon = weapon_of(*inst)) {
        return frame_of(*weapon, 0);
    }
    const auto index = static_cast<std::size_t>(inst - instances_.data());
    for (const Instance& o : instances_) {
        if (o.owner && *o.owner == index && o.slot == Instance::Slot::Ornament && o.model && o.model->mdl &&
            o.path.find("weapons/") != std::string::npos) {
            if (const auto at = frame_of(o, 0)) {
                return at;
            }
        }
    }
    return std::nullopt;
}

std::optional<CharacterRenderer::AttachmentFrame> CharacterRenderer::frame_of(const Instance& inst,
                                                                                std::size_t index) {
    if (!inst.posed || index >= inst.model->mdl->attachments.size()) {
        return std::nullopt;
    }
    const formats::MdlAttachment& at = inst.model->mdl->attachments[index];
    if (at.bone < 0 || static_cast<std::size_t>(at.bone) >= inst.model->mdl->bones.size()) {
        return std::nullopt;
    }
    const auto bone = static_cast<std::size_t>(at.bone);
    const std::array<float, 3> o{at.local[0][3], at.local[1][3], at.local[2][3]};
    AttachmentFrame f;
    f.origin = point_at(inst, bone, o);
    // Its axes: the ends of its matrix's columns, less its origin.
    std::array<float, 3>* axes[] = {&f.forward, &f.left, &f.up};
    for (std::size_t c = 0; c < 3; ++c) {
        const std::array<float, 3> end =
            point_at(inst, bone, {o[0] + at.local[0][c], o[1] + at.local[1][c], o[2] + at.local[2][c]});
        for (std::size_t k = 0; k < 3; ++k) {
            (*axes[c])[k] = end[k] - f.origin[k];
        }
    }
    return f;
}

std::optional<std::array<float, 3>> CharacterRenderer::bone_position(std::int32_t entity, std::string_view bone) const {
    const Instance* inst = instance_of(entity);
    if (!inst || !inst->posed) {
        return std::nullopt;
    }
    const auto b = bone_index(*inst, bone);
    return b ? std::optional(bone_at(*inst, *b)) : std::nullopt;
}

std::optional<std::array<float, 3>> CharacterRenderer::held_bone_position(std::int32_t entity,
                                                                         std::string_view bone) const {
    const Instance* inst = instance_of(entity);
    if (!inst) {
        return std::nullopt;
    }
    const auto owner = static_cast<std::size_t>(inst - instances_.data());
    for (const Instance& w : instances_) {
        if (w.owner && *w.owner == owner && w.posed && w.model && w.model->mdl) {
            if (const auto b = bone_index(w, bone)) {
                return bone_at(w, *b);
            }
        }
    }
    return std::nullopt;
}

std::vector<CharacterRenderer::Segment> CharacterRenderer::hitbox_tree(std::int32_t entity) const {
    std::vector<Segment> out;
    const Instance* inst = instance_of(entity);
    if (!inst || !inst->posed || inst->model->mdl->hitbox_sets.empty()) {
        return out;
    }
    // The tree's attach point is -1 (the server's AttachPoint, vampire.dll
    // 0x100fafa0), so every bone with a hitbox is marked; then a segment
    // from each marked bone to each child, kept only when longer than 2
    // (client.dll 0x100b0540, the constant at 0x1022559c).
    const auto& bones = inst->model->mdl->bones;
    std::vector<bool> marked(bones.size(), false);
    for (const formats::MdlHitbox& h : inst->model->mdl->hitbox_sets.front().hitboxes) {
        if (h.bone >= 0 && static_cast<std::size_t>(h.bone) < bones.size()) {
            marked[static_cast<std::size_t>(h.bone)] = true;
        }
    }
    for (std::size_t b = 0; b < bones.size(); ++b) {
        const std::int32_t parent = bones[b].parent;
        if (parent < 0 || !marked[static_cast<std::size_t>(parent)]) {
            continue;
        }
        const auto from = bone_at(*inst, static_cast<std::size_t>(parent));
        const auto to = bone_at(*inst, b);
        if (std::hypot(to[0] - from[0], to[1] - from[1], to[2] - from[2]) > 2.0f) {
            out.push_back({from, to});
        }
    }
    return out;
}

std::optional<std::array<float, 3>> CharacterRenderer::hitbox_point(std::int32_t entity, std::string_view bone) const {
    const Instance* inst = instance_of(entity);
    if (!inst || !inst->posed || inst->model->mdl->bones.empty()) {
        return std::nullopt;
    }
    const auto& mdl = *inst->model->mdl;
    const std::size_t b = bone_index(*inst, bone).value_or(0);
    // The first hitbox on the bone or under it (the parent chain walked up);
    // its centre is taken in the named bone's space, not its own bone's, as
    // the original does (so the root's "point" is the pelvis box's centre
    // put in the root's space).
    if (!mdl.hitbox_sets.empty()) {
        for (const formats::MdlHitbox& h : mdl.hitbox_sets.front().hitboxes) {
            for (std::int32_t at = h.bone; at >= 0 && static_cast<std::size_t>(at) < mdl.bones.size();
                 at = mdl.bones[static_cast<std::size_t>(at)].parent) {
                if (static_cast<std::size_t>(at) == b) {
                    return point_at(*inst, b,
                                    {(h.min[0] + h.max[0]) * 0.5f, (h.min[1] + h.max[1]) * 0.5f,
                                     (h.min[2] + h.max[2]) * 0.5f});
                }
            }
        }
    }
    // None: the bone. *OpenBL's:* the original moves to the bone's parent
    // from the second frame on (its update takes a hitbox-less segment as a
    // bone from its parent); no vanilla Bone effect is on such a bone.
    return bone_at(*inst, b);
}

std::vector<CharacterRenderer::Segment> CharacterRenderer::hitbox_axes(std::int32_t entity,
                                                                       std::string_view bone) const {
    std::vector<Segment> out;
    const Instance* inst = instance_of(entity);
    if (!inst || !inst->posed || inst->model->mdl->bones.empty() || inst->model->mdl->hitbox_sets.empty()) {
        return out;
    }
    const std::size_t b = bone_index(*inst, bone).value_or(0);
    for (const formats::MdlHitbox& h : inst->model->mdl->hitbox_sets.front().hitboxes) {
        if (h.bone < 0 || static_cast<std::size_t>(h.bone) != b) {
            continue;
        }
        std::size_t axis = 0;
        for (std::size_t k = 1; k < 3; ++k) {
            if (h.max[k] - h.min[k] > h.max[axis] - h.min[axis]) {
                axis = k;
            }
        }
        std::array<float, 3> from{(h.min[0] + h.max[0]) * 0.5f, (h.min[1] + h.max[1]) * 0.5f,
                                  (h.min[2] + h.max[2]) * 0.5f};
        std::array<float, 3> to = from;
        from[axis] = h.min[axis];
        to[axis] = h.max[axis];
        out.push_back({point_at(*inst, b, from), point_at(*inst, b, to)});
    }
    return out;
}

std::vector<std::string> CharacterRenderer::hitbox_bones(std::int32_t entity) const {
    std::vector<std::string> out;
    const Instance* inst = instance_of(entity);
    if (!inst || !inst->model || !inst->model->mdl || inst->model->mdl->hitbox_sets.empty()) {
        return out;
    }
    const auto& bones = inst->model->mdl->bones;
    for (const formats::MdlHitbox& h : inst->model->mdl->hitbox_sets.front().hitboxes) {
        if (h.bone >= 0 && static_cast<std::size_t>(h.bone) < bones.size()) {
            out.push_back(bones[static_cast<std::size_t>(h.bone)].name);
        }
    }
    return out;
}

void CharacterRenderer::apply_flex(Instance& inst, const std::map<std::string, float>& face) const {
    inst.flex_deltas.clear();
    inst.mouth_open = 0.0f;
    const Model* model = inst.model;
    if ((flex_controllers_.empty() && face.empty() && inst.flexes.empty()) || !model || !model->mdl ||
        model->flexes.empty()) {
        return;
    }
    const auto& mdl = *model->mdl;
    auto controllers = anim::default_flex_controllers(mdl);
    for (const auto& [name, value] : flex_controllers_) {
        anim::set_flex_controller(mdl, controllers, name, value);
    }
    for (const auto& [name, value] : inst.flexes) {
        anim::set_flex_controller(mdl, controllers, name, value);
    }
    for (const auto& [name, value] : face) {
        anim::set_flex_controller(mdl, controllers, name, value);
    }
    const auto weights = anim::evaluate_flex_rules(mdl, controllers, inst.gaze_up);
    inst.flex_dirty = false;
    if (!mdl.mouths.empty()) {
        const std::int32_t flex = mdl.mouths.front().flex;
        inst.mouth_open = flex >= 0 && static_cast<std::size_t>(flex) < weights.size() ? weights[static_cast<std::size_t>(flex)] : 0.0f;
    }
    inst.flex_deltas.assign(std::size_t{model->flex_slots} * 8, 0.0f);
    bool any = false;
    for (const ModelFlex& f : model->flexes) {
        const float w =
            f.flex >= 0 && static_cast<std::size_t>(f.flex) < weights.size() ? weights[static_cast<std::size_t>(f.flex)] : 0.0f;
        const float scale = anim::mesh_flex_scale(f.targets, w);
        if (scale == 0.0f) {
            continue;
        }
        any = true;
        for (const ModelFlex::Delta& d : f.deltas) {
            for (std::size_t k = 0; k < 3; ++k) {
                inst.flex_deltas[std::size_t{d.slot} * 8 + k] += scale * d.position[k];
                inst.flex_deltas[std::size_t{d.slot} * 8 + 4 + k] += scale * d.normal[k];
            }
        }
    }
    if (!any) {
        inst.flex_deltas.clear();
    }
}

void CharacterRenderer::set_face(std::int32_t entity, const std::map<std::string, float>& controllers) {
    if (controllers.empty()) {
        faces_.erase(entity);
    } else {
        faces_[entity] = controllers;
    }
    for (Instance& inst : instances_) {
        if (inst.entity == entity && (!inst.face.empty() || !controllers.empty())) {
            inst.face = controllers;
            apply_flex(inst, inst.face);
            inst.blinking = false;
        }
    }
}

void CharacterRenderer::update_blink(Instance& inst, float time) const {
    if (!inst.blinks || inst.unblinking) {
        if (inst.flex_dirty || inst.blinking) {
            apply_flex(inst, inst.face); // (A blink begun is over, its eyes open.)
            inst.blinking = false;
        }
        inst.blink_start = -1.0f;
        return;
    }
    const auto random = [&] {
        inst.blink_seed = inst.blink_seed * 1664525u + 1013904223u;
        return static_cast<float>(inst.blink_seed >> 8) / static_cast<float>(1u << 24);
    };
    if (inst.next_blink <= 0.0f || inst.next_blink - time > 6.0f) {
        // The first blink (or after the clock went back): within 6 s, so
        // crowds do not blink together.
        inst.next_blink = time + 6.0f * random();
        inst.blink_start = -1.0f;
    } else if (time >= inst.next_blink) {
        // Farther than 512 units from the player: the countdown starts again
        // with no blink (vampire.dll 0x102bff20 does not count down there).
        // The player's own body blinks wherever it is (not traced).
        const float dx = inst.transform[12] - (blink_centre_ ? (*blink_centre_)[0] : 0.0f);
        const float dy = inst.transform[13] - (blink_centre_ ? (*blink_centre_)[1] : 0.0f);
        const float dz = inst.transform[14] - (blink_centre_ ? (*blink_centre_)[2] : 0.0f);
        const bool near = !blink_centre_ || dx * dx + dy * dy + dz * dz < 512.0f * 512.0f ||
                          (player_ && &inst == &instances_[player_->instance]);
        if (near) {
            inst.blink_start = inst.next_blink;
        }
        inst.next_blink = std::max(inst.next_blink, time) + 2.5f + 3.5f * random();
    }
    const float b = inst.blink_start >= 0.0f ? anim::blink_weight(time - inst.blink_start) : 0.0f;
    if (b > 0.0f || inst.blinking || inst.flex_dirty) {
        auto controllers = inst.face;
        controllers["blink"] = b;
        apply_flex(inst, controllers);
        inst.blinking = b > 0.0f;
    }
}

std::optional<bool> CharacterRenderer::posed(std::int32_t entity) const {
    for (const Instance& inst : instances_) {
        if (inst.entity == entity) {
            return inst.posed;
        }
    }
    return std::nullopt;
}

namespace {

// A bind-pose vertex moved by the current skinning matrices.
anim::Vec3 skin(const std::vector<formats::MdlMatrix>& skinning, const formats::MdlVertex& v) {
    anim::Vec3 out{};
    for (std::size_t k = 0; k < v.weights.size(); ++k) {
        if (v.weights[k] == 0 || v.bones[k] >= skinning.size()) {
            continue;
        }
        const auto& m = skinning[v.bones[k]];
        const float w = static_cast<float>(v.weights[k]) / 255.0f;
        for (std::size_t r = 0; r < 3; ++r) {
            out[r] += w * (m[r][0] * v.position[0] + m[r][1] * v.position[1] + m[r][2] * v.position[2] + m[r][3]);
        }
    }
    return out;
}

anim::Vec3 transform(const formats::MdlMatrix& m, const anim::Vec3& p) {
    return {m[0][0] * p[0] + m[0][1] * p[1] + m[0][2] * p[2] + m[0][3],
            m[1][0] * p[0] + m[1][1] * p[1] + m[1][2] * p[2] + m[1][3],
            m[2][0] * p[0] + m[2][1] * p[1] + m[2][2] * p[2] + m[2][3]};
}

// An eyeball in the model's posed space: its centre, up, and the way it
// rests (-forward), by its bone's pose (the skinning after the bind pose).
struct EyeballPose {
    glm::vec3 origin{}, up{}, rest{};
    formats::MdlMatrix bone{}; // Bone to model.
};
std::optional<EyeballPose> eyeball_pose(const std::vector<formats::MdlMatrix>& skinning,
                                        const std::vector<formats::MdlBone>& bones, const formats::MdlEyeball& eye) {
    const auto b = static_cast<std::size_t>(eye.bone);
    if (eye.bone < 0 || b >= skinning.size() || b >= bones.size()) {
        return std::nullopt;
    }
    const formats::MdlMatrix m = concat(skinning[b], invert(bones[b].pose_to_bone));
    const auto rotate = [&](const std::array<float, 3>& v) {
        return glm::vec3(m[0][0] * v[0] + m[0][1] * v[1] + m[0][2] * v[2],
                         m[1][0] * v[0] + m[1][1] * v[1] + m[1][2] * v[2],
                         m[2][0] * v[0] + m[2][1] * v[1] + m[2][2] * v[2]);
    };
    const glm::vec3 up = rotate(eye.up), forward = rotate(eye.forward);
    if (glm::length(up) < 1e-6f || glm::length(forward) < 1e-6f) {
        return std::nullopt;
    }
    const auto o = transform(m, eye.origin);
    return EyeballPose{{o[0], o[1], o[2]}, glm::normalize(up), -glm::normalize(forward), m};
}

// An eye as it looks (model space): turned to `target` (model space), or
// with none the way it rests, then 2 z_offset to its side; its right and up.
struct EyeAim {
    glm::vec3 right{}, up{}, forward{};
};
EyeAim aim_eye(const EyeballPose& eye, float z_offset, const std::optional<glm::vec3>& target) {
    glm::vec3 forward = eye.rest;
    if (target && glm::length(*target - eye.origin) > 1e-3f) {
        forward = glm::normalize(*target - eye.origin);
    }
    glm::vec3 right = glm::cross(forward, eye.up);
    if (glm::length(right) < 1e-6f) {
        right = glm::cross(eye.rest, eye.up);
    }
    right = glm::normalize(right);
    forward = glm::normalize(forward + 2.0f * z_offset * right);
    right = glm::normalize(glm::cross(forward, eye.up));
    return {right, glm::normalize(glm::cross(right, forward)), forward};
}

// Source's R_StudioEyeballPosition (StudioRender.dll 0x2c0502c0): the iris
// texture's u and v rows over model-space positions, the iris turned to
// `target` (model space), or with none the way the eyeball rests, then
// 2 z_offset to its side. It spans 1 / iris_scale units.
std::pair<std::array<float, 4>, std::array<float, 4>> iris_rows(const EyeballPose& eye, const formats::MdlEyeball& ball,
                                                                const std::optional<glm::vec3>& target) {
    const EyeAim aim = aim_eye(eye, ball.z_offset, target);
    const float scale = ball.iris_scale > 0.0f ? ball.iris_scale : 1.0f;
    const glm::vec3 u = -scale * aim.right, v = -scale * aim.up;
    return {{u.x, u.y, u.z, 0.5f - glm::dot(u, eye.origin)}, {v.x, v.y, v.z, 0.5f - glm::dot(v, eye.origin)}};
}

// The Teeth shader's row for a mesh (skinned.hlsl's teeth_light): the
// forward its normals are lit by, in model space, then how lit the mouth is.
// StudioRender.dll sets both for each draw of a material of the client's
// mouth shader (R_MouthSetupVertexShader, 0x2c051590): the model's first
// mouth's forward turned by its bone and reversed, and that mouth's flex
// held to 0..1. Any other Teeth material keeps the shader's own values
// (stdshader_dx8.dll 0x1000f5df, 0x1000f51f): the world's +x, whichever way
// the character stands, and 1. `to_world`: the model's transform, column-major.
std::array<float, 4> teeth_row(const RenderMaterial& material, const formats::MdlFile& mdl,
                               const std::vector<formats::MdlMatrix>& skinning, const std::array<float, 16>& to_world,
                               float mouth_open) {
    if (material.mouth_shader && !mdl.mouths.empty()) {
        const formats::MdlMouth& mouth = mdl.mouths.front();
        const auto b = static_cast<std::size_t>(mouth.bone);
        if (mouth.bone >= 0 && b < skinning.size() && b < mdl.bones.size()) {
            const formats::MdlMatrix m = concat(skinning[b], invert(mdl.bones[b].pose_to_bone));
            const auto& f = mouth.forward;
            const glm::vec3 forward(m[0][0] * f[0] + m[0][1] * f[1] + m[0][2] * f[2],
                                    m[1][0] * f[0] + m[1][1] * f[1] + m[1][2] * f[2],
                                    m[2][0] * f[0] + m[2][1] * f[1] + m[2][2] * f[2]);
            if (glm::length(forward) > 1e-6f) {
                const glm::vec3 out = -glm::normalize(forward);
                return {out.x, out.y, out.z, std::clamp(mouth_open, 0.0f, 1.0f)};
            }
        }
    }
    // The world's x axis over model space: the transform's x row.
    const glm::vec3 x(to_world[0], to_world[4], to_world[8]);
    const glm::vec3 out = glm::length(x) > 1e-6f ? glm::normalize(x) : glm::vec3(1.0f, 0.0f, 0.0f);
    return {out.x, out.y, out.z, 1.0f};
}

// A cloth piece's particles as skinned now, in the world (StudioRender.dll
// simulates cloth in the world: its bone matrices are pose to world).
std::vector<anim::Vec3> world_particles(const std::vector<formats::MdlMatrix>& skinning,
                                        const formats::MdlMatrix& to_world,
                                        const std::vector<formats::MdlVertex>& particles) {
    std::vector<anim::Vec3> out;
    out.reserve(particles.size());
    for (const auto& v : particles) {
        out.push_back(transform(to_world, skin(skinning, v)));
    }
    return out;
}

// The player's capsule in the cloth of the characters round it (client.dll
// 0x10092c00): 18 units round, from its feet 72 units up, 10 units ahead of
// them along its yaw.
constexpr float kClothPlayerRadius = 18.0f;
constexpr float kClothPlayerHeight = 72.0f;
constexpr float kClothPlayerAhead = 10.0f;
// The original drops a piece of cloth that has not been drawn for three
// frames and makes it anew when it is (StudioRender.dll 0x2c001030).
constexpr std::uint64_t kClothDropFrames = 3;

constexpr std::uint32_t kAlphaTest = 1;
constexpr std::uint32_t kPixelLight = 2; // Lit at each pixel (skinned.hlsl; OpenBL's Model Lighting).
constexpr std::uint32_t kUnlit = 4;
constexpr std::uint32_t kSelfIllum = 8;
constexpr std::uint32_t kTranslucent = 16;
constexpr std::uint32_t kEyes = 32;
constexpr std::uint32_t kTeeth = 64; // The Teeth shader (skinned.hlsl's teeth_light; RenderMaterial::teeth).
constexpr std::uint32_t kAdditive = 128;
constexpr std::uint32_t kEnvmap = 256;
constexpr std::uint32_t kEnvmapMaskShift = 9;
constexpr std::uint32_t kBump = 2048;
constexpr std::uint32_t kVampire = 4096; // Eyes with $vampire: the iris unlit (RenderMaterial::eyes_vampire).
constexpr std::uint32_t kDetail = 8192; // $detail.
constexpr std::uint32_t kShadowBuild = 16384;
constexpr std::uint32_t kFade = 32768;
// How a sheer forced material reflects: so many mips under the stored
// cubemap's size, and with so much of its colour. Crisp and in full colour, a
// room's shapes show as blotches on the body (a diner's red seats).
constexpr float kSheerSoften = 0.5f, kSheerSaturation = 0.2f;
// Eyes: the eyeball in the mesh's MaterialParams (the iris's rows in
// transform2_u/v, the ball and its aim in envmap_tint and envmap_tone).
constexpr std::uint32_t kIrisProjected = 65536;
constexpr std::uint32_t kOverlay = 131072;      // One colour, whatever the material (set_overlay).
constexpr std::uint32_t kModulate = 262144;     // A DecalModulate decal (skinned.hlsl).
constexpr std::uint32_t kRefract = 524288;      // A Refract material over the body (skinned.hlsl; draw_refraction).
constexpr std::uint32_t kBurn = 1048576;        // Burning to ash (skinned.hlsl; set_burn): overlay.x the fade.
constexpr std::uint32_t kSkin = 2097152;        // OpenBL's skin or eyes shading (skinned.hlsl; RenderMaterial::skin).
constexpr std::uint32_t kSkinHead = 4194304;    // With kSkin or kWet: a head or face, skin all over.
constexpr std::uint32_t kWet = 8388608;         // OpenBL's wet characters (skinned.hlsl; update_wetness).
constexpr std::uint32_t kKindred = 4096;        // kVampire's bit, on skin: a Kindred's, colder (skinned.hlsl).
constexpr std::uint32_t kHair = 16777216;       // With kWet: hair (RenderMaterial::hair).
// The LOD blend (OpenBL's; render/model_lod.hpp's LodBlend), as the props':
// 6 bits, the next LOD's share of the samples in 64ths (0: no blend), and
// which of the two this draw is.
constexpr std::uint32_t kLodBlendShift = 25;
constexpr std::uint32_t kLodNext = 1u << 31;

// Height above an NPC's origin at which its lighting is sampled (roughly chest height).
constexpr float kLightingHeight = 40.0f;

// Shadows (docs/RENDERING.md#character-shadows), OpenBL's own. A character
// casts one from each of its two local lights, as dark as that light's share
// of all the light that reaches it, and none from a light weaker than about
// kShadowMinLight (in lightmap units; the original's: sm_hub_1's barrel fire
// casts the shadow of a bum it reaches with 0.55, and in the sp_tutorial_1
// office, where no light reaches the player with more than about 0.1, there
// is none), fading in over it rather than cut off there.
constexpr float kShadowMinLight = 0.25f;
constexpr float kShadowShareGain = 2.0f;       // A light bringing half the light casts a full shadow.
constexpr float kShadowEase = 0.15f;           // Seconds: how quickly a shadow follows a change of its light.
constexpr float kShadowRadius = 48.0f;         // Round the character's centre: what a light's depth map sees.
constexpr std::uint32_t kShadowSize = 256;     // Depth map texels per side.
constexpr float kShadowDepthRange = 16384.0f;  // shaders/color.hlsli's: the farthest depth a map holds.
constexpr float kSunDistance = 2048.0f;        // A directional light's depth map is seen from this far along it.
constexpr float kShadowReach = 160.0f;         // Receivers are gathered this far round the feet,
constexpr float kShadowRegather = 48.0f;       // and again once the feet are this far from where they were.
// OpenBL's: so many characters begin gathering a frame, the others the frames
// after, and each gathers on a thread of its own, a frame or two (looking
// through the map takes 2 ms in a street and up to 12 in the Chinese temple,
// whose props have many triangles: with a fight's worth of guards on the move
// that was 10 to 20 ms of most frames). The first frame of a map gathers them
// all, and waits for them.
constexpr int kShadowGathersPerFrame = 2;
constexpr float kShadowLift = 0.25f;           // Receivers take their shade this far off their surfaces (shadow.hlsl's kOffset).
constexpr float kCharacterCentre = 36.0f;      // Above the origin; the standing box is 32 x 32 x 72.
constexpr float kContactShadow = 0.5f;         // How dark the contact shadow's middle is (of the shadow colour).
// Of it (OpenBL's body shade), what the light's rows, a receiver's three and the body's two leave before its capsules.
constexpr std::size_t kBodyFloats = 12 + 20 * 3 + 12;
// Simple's blob reaches this far up and down the body from its middle, seen
// side on; foreshortened as the light rises, never under shadow.hlsl's
// kBlobHalfWidth (24, round from straight above).
constexpr float kBlobHalfHeight = 44.0f;
constexpr float kBlobHalfWidth = 24.0f;
static_assert(kSunDistance + kShadowRadius < kShadowDepthRange);

struct ShadowPushConstants {
    float mvp[16];
    float params[4]; // shaders/shadow.hlsl: the mode; depth texels per side; not the ground; the body's capsules.
};

float luminance(const std::array<float, 3>& c) {
    return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

bool same_light(const LocalLight& a, const LocalLight& b) {
    return a.type == b.type && a.position == b.position && a.direction == b.direction;
}

// What a shadow can fall on in the box: the triangles of the world faces in
// the leaves overlapping it, and of displacements, that are drawn lit and
// opaque, and of the static props overlapping it (not the self-illuminated
// ones: a glowing surface keeps its glow). As position, normal and texture
// coordinate, lifted off their surfaces so they draw over them; whether one
// faces a light is for the shader. A self-illuminated face of the world, which
// may be a wall with its window lit, goes to `glowing` by its texture, for
// the shader to tell the two apart. `surface` tells of a BspTexData whether it
// takes shadows, and the texture of one that glows. Runs on any thread.
constexpr std::size_t kReceiverFloats = 8;
constexpr std::int32_t kNoReceiver = 0x4 | 0x8 | 0x10 | 0x80; // A face's SURF_ flags: sky, warp, trans, nodraw.
template <typename Surface>
std::vector<float> shadow_receivers(const formats::BspFile& bsp, const std::vector<Surface>& surfaces,
                                    const formats::Vec3& mins, const formats::Vec3& maxs,
                                    const std::vector<std::size_t>& disp_faces,
                                    const std::vector<ShadowReceiverProp>& props,
                                    std::map<const rhi::Texture*, std::vector<float>>& glowing) {
    std::vector<float> plain;
    std::vector<float>* out = &plain;
    // `n`: which side is the front (the triangle's normal is turned to it); zero: the winding's.
    const auto add = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& front,
                         const std::array<std::array<float, 2>, 3>& uv = {}) {
        for (std::size_t k = 0; k < 3; ++k) {
            const auto i = static_cast<glm::length_t>(k);
            const float lo = std::min({a[i], b[i], c[i]}), hi = std::max({a[i], b[i], c[i]});
            if (hi < mins[k] || lo > maxs[k]) {
                return;
            }
        }
        glm::vec3 n = glm::cross(b - a, c - a);
        const float len = glm::length(n);
        if (len < 1e-6f) {
            return;
        }
        n /= len;
        if (glm::dot(n, front) < 0.0f) {
            n = -n;
        }
        const std::array<glm::vec3, 3> corners{a, b, c};
        for (std::size_t k = 0; k < 3; ++k) {
            const glm::vec3 lifted = corners[k] + n * kShadowLift;
            out->insert(out->end(), {lifted.x, lifted.y, lifted.z, n.x, n.y, n.z, uv[k][0], uv[k][1]});
        }
    };
    std::vector<std::size_t> faces;
    for (const std::uint32_t leaf : formats::leaves_in_box(bsp, mins, maxs)) {
        const auto& l = bsp.leafs[leaf];
        for (std::uint32_t i = 0; i < l.num_leaf_faces; ++i) {
            const std::size_t k = std::size_t{l.first_leaf_face} + i;
            if (k < bsp.leaf_faces.size()) {
                faces.push_back(bsp.leaf_faces[k]);
            }
        }
    }
    faces.insert(faces.end(), disp_faces.begin(), disp_faces.end());
    std::sort(faces.begin(), faces.end());
    faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    for (const std::size_t f : faces) {
        if (f >= bsp.faces.size()) {
            continue;
        }
        const formats::BspFace& face = bsp.faces[f];
        if (face.texinfo >= bsp.texinfos.size() || face.plane >= bsp.planes.size()) {
            continue;
        }
        const formats::BspTexInfo& ti = bsp.texinfos[face.texinfo];
        if ((ti.flags & kNoReceiver) != 0 || ti.texdata < 0 || static_cast<std::size_t>(ti.texdata) >= surfaces.size()) {
            continue;
        }
        const Surface& m = surfaces[static_cast<std::size_t>(ti.texdata)];
        if (!m.takes) {
            continue;
        }
        out = m.glowing ? &glowing[m.glowing] : &plain;
        // Its front: the face's own plane faces out of its front; `side` tells only how it lies against its node's plane (docs/formats/maps.md).
        const formats::Vec3 pn = bsp.planes[face.plane].normal;
        const glm::vec3 front(pn[0], pn[1], pn[2]);
        const formats::BspFaceMesh mesh = formats::build_face_mesh(bsp, f);
        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const auto& a = mesh.positions[mesh.indices[t]];
            const auto& b = mesh.positions[mesh.indices[t + 1]];
            const auto& c = mesh.positions[mesh.indices[t + 2]];
            std::array<std::array<float, 2>, 3> uv{};
            for (std::size_t k = 0; k < 3; ++k) {
                uv[k] = mesh.uvs[mesh.indices[t + k]];
            }
            add(glm::vec3(a[0], a[1], a[2]), glm::vec3(b[0], b[1], b[2]), glm::vec3(c[0], c[1], c[2]), front, uv);
        }
    }
    out = &plain;
    for (const ShadowReceiverProp& prop : props) {
        bool overlaps = prop.positions && prop.indices;
        for (std::size_t k = 0; k < 3; ++k) {
            overlaps = overlaps && prop.maxs[k] >= mins[k] && prop.mins[k] <= maxs[k];
        }
        if (!overlaps) {
            continue;
        }
        const glm::mat4 m = glm::make_mat4(prop.transform.data());
        const auto& positions = *prop.positions;
        const auto& indices = *prop.indices;
        const auto at = [&](std::uint32_t i) {
            const formats::Vec3& p = positions[i];
            return glm::vec3(m * glm::vec4(p[0], p[1], p[2], 1.0f));
        };
        for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
            if (indices[t] >= positions.size() || indices[t + 1] >= positions.size() ||
                indices[t + 2] >= positions.size()) {
                continue;
            }
            const glm::vec3 a = at(indices[t]), b = at(indices[t + 1]), c = at(indices[t + 2]);
            // Its front: clockwise as seen from it (Direct3D's winding; the
            // other way, the receivers were lifted into the props and hidden).
            add(a, b, c, glm::cross(c - a, b - a));
        }
    }
    return plain;
}

formats::Vec3 parse_vec3(const formats::BspEntity& e, const char* key) {
    formats::Vec3 v{};
    if (auto it = e.find(key); it != e.end()) {
        std::istringstream(it->second) >> v[0] >> v[1] >> v[2];
    }
    return v;
}

} // namespace

void CharacterRenderer::update_gaze(Instance& inst) const {
    std::vector<std::array<float, 3>> gaze;
    if (inst.view_target && inst.posed && inst.model && inst.model->mdl) {
        const auto t = transform(invert(rows_of(inst.transform)), *inst.view_target);
        const glm::vec3 target(t[0], t[1], t[2]);
        for (const auto& part : inst.model->mdl->body_parts) {
            for (const auto& model : part.models) {
                for (const formats::MdlEyeball& eye : model.eyeballs) {
                    const auto pose = eyeball_pose(inst.skinning, inst.model->mdl->bones, eye);
                    if (!pose) {
                        gaze.push_back(eye.up);
                        continue;
                    }
                    // Into the bone's space: the transpose of its rotation.
                    const glm::vec3 u = aim_eye(*pose, eye.z_offset, target).up;
                    const formats::MdlMatrix& m = pose->bone;
                    gaze.push_back({m[0][0] * u.x + m[1][0] * u.y + m[2][0] * u.z,
                                    m[0][1] * u.x + m[1][1] * u.y + m[2][1] * u.z,
                                    m[0][2] * u.x + m[1][2] * u.y + m[2][2] * u.z});
                }
            }
        }
    }
    bool changed = gaze.size() != inst.gaze_up.size();
    for (std::size_t i = 0; !changed && i < gaze.size(); ++i) {
        for (std::size_t k = 0; k < 3; ++k) {
            changed = changed || std::abs(gaze[i][k] - inst.gaze_up[i][k]) > 0.002f;
        }
    }
    if (changed) {
        inst.gaze_up = std::move(gaze);
        inst.flex_dirty = true;
    }
}

bool CharacterRenderer::in_view(std::int32_t entity) const {
    const Instance* inst = instance_of(entity);
    return inst && inst->in_view;
}

void CharacterRenderer::set_view_target(std::int32_t entity, std::optional<std::array<float, 3>> target) {
    for (Instance& inst : instances_) {
        if (inst.entity == entity) {
            inst.view_target = target;
        }
    }
}

bool CharacterRenderer::play_gesture(std::int32_t entity, std::string_view label, float start, float duration) {
    for (Instance& inst : instances_) {
        if (inst.entity != entity || !inst.player || inst.path.empty() || inst.owner) {
            continue;
        }
        const auto found = library_.find_sequence(
            inst.path, [&](const formats::MdlSequence& s) { return formats::iequals(s.label, label); });
        if (!found) {
            return false;
        }
        inst.player->gesture(found->file, found->sequence, start, duration);
        return true;
    }
    return false;
}

void CharacterRenderer::end_gesture(std::int32_t entity, float time, float seconds) {
    for (Instance& inst : instances_) {
        if (inst.entity == entity && inst.player) {
            inst.player->end_gesture(time, seconds);
        }
    }
}

std::optional<CharacterRenderer::Eyes> CharacterRenderer::eyes(std::int32_t entity) const {
    const Instance* inst = instance_of(entity);
    if (!inst || !inst->posed || !inst->model || !inst->model->mdl || inst->skin >= inst->model->skins.size()) {
        return std::nullopt;
    }
    glm::vec3 position(0.0f), forward(0.0f);
    std::vector<const formats::MdlEyeball*> seen;
    for (const Mesh& mesh : inst->model->skins[inst->skin]) {
        if (!mesh.eyeball || std::find(seen.begin(), seen.end(), mesh.eyeball) != seen.end()) {
            continue;
        }
        seen.push_back(mesh.eyeball);
        if (const auto pose = eyeball_pose(inst->skinning, inst->model->mdl->bones, *mesh.eyeball)) {
            position += pose->origin;
            forward += pose->rest;
        }
    }
    if (seen.empty() || glm::length(forward) < 1e-6f) {
        return std::nullopt;
    }
    position /= static_cast<float>(seen.size());
    const formats::MdlMatrix m = rows_of(inst->transform);
    const auto p = transform(m, {position.x, position.y, position.z});
    const glm::vec3 f = glm::normalize(glm::vec3(m[0][0] * forward.x + m[0][1] * forward.y + m[0][2] * forward.z,
                                                 m[1][0] * forward.x + m[1][1] * forward.y + m[1][2] * forward.z,
                                                 m[2][0] * forward.x + m[2][1] * forward.y + m[2][2] * forward.z));
    return Eyes{p, {f.x, f.y, f.z}};
}


// A model's vertices, indices, flexes and cloth as load_model makes them,
// before the device and the materials take part: what can be made on any thread.
struct CharacterRenderer::Geometry {
    std::shared_ptr<const formats::MdlFile> mdl; // ModelLibrary's; null: no model.
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices; // LOD 0's triangles; empty: no model.
    std::vector<std::uint32_t> decal_indices;
    std::vector<std::array<std::int32_t, 2>> decal_parts; // Each decal triangle's body part and model.
    struct MeshRange {
        std::uint32_t first, count;
        std::int32_t material;
        const formats::MdlEyeball* eyeball = nullptr;
        std::vector<std::array<std::uint32_t, 2>> lods; // Into lod_indices.
        std::int32_t part = 0, choice = 0;              // Its body part, and which of the part's models.
    };
    std::vector<MeshRange> ranges;
    std::vector<std::uint32_t> lod_indices; // LOD 1 on, after LOD 0's.
    std::vector<float> lod_switch;
    std::vector<ModelFlex> flexes;
    std::uint32_t flex_slots = 0;
    std::vector<ClothPiece> cloth;
    std::uint32_t cloth_particles = 0;
    std::vector<ClothCapsule> capsules;
    std::vector<ClothSphere> spheres;
    std::exception_ptr error; // Thrown making it; load_model throws it again.
};

std::shared_ptr<const formats::MdlFile> ModelLibrary::load(const std::string& path) {
    if (auto it = files_.find(path); it != files_.end()) {
        return it->second;
    }
    auto file = assets_.model(path); // Parsed once for everyone (vfs::GameFileSystem::model).
    files_.emplace(path, file);
    return file;
}

CharacterRenderer::CharacterRenderer(rhi::Device& device, MaterialSystem& materials, const AssetSource& assets,
                                     const formats::BspFile& bsp, const CharacterOptions& options)
    : device_(device), materials_(materials), assets_(assets), bsp_(bsp),
      lighting_(std::make_unique<PropLighting>(bsp)), cloth_(options.cloth), library_(assets),
      flex_controllers_(options.flex_controllers), lamp_maps_(options.lamp_maps) {
    for (const rhi::Texture*& map : lamp_maps_) {
        map = map ? map : materials_.white(); // Never read: no lamp's rows name it.
    }
    rhi::PipelineDesc pd;
    pd.alpha_to_coverage = true; // OpenBL's: alpha-tested edges smoothed under anti-aliasing.
    pd.vertex.spirv = openbl_skinned_vs;
    pd.pixel.spirv = openbl_skinned_ps;
    pd.vertex_stride = sizeof(Vertex);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0},
                     {1, rhi::Format::RG32_Float, 12},
                     {2, rhi::Format::RGB32_Float, 20},
                     {3, rhi::Format::RGBA16_UInt, 32},
                     {4, rhi::Format::RGBA8_UNorm, 40},
                     {5, rhi::Format::R32_Float, 44},
                     {6, rhi::Format::R32_Float, 48},
                     {7, rhi::Format::RGBA32_Float, 52}};
    // Base, iris, envmap (cube), envmap mask, bump map, detail; the casting lamps' depth maps;
    // the character's own shadow lights' (white but for one that shades itself).
    pd.texture_count = 6 + kLampMaps + kSelfMaps;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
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
    overlay_modulate_ = device.create_pipeline(pd);
    // And each for a body turning into its next LOD.
    pd.pixel.spirv = openbl_skinned_lod_ps;
    pd.pixel_entry = "ps_lod";
    lod_overlay_modulate_ = device.create_pipeline(pd);
    for (std::size_t b = 0; b < 3; ++b) {
        for (std::size_t c = 0; c < 2; ++c) {
            pd.blend = blends[b];
            pd.depth_write = b == 0;
            pd.cull = c == 0 ? rhi::CullMode::Back : rhi::CullMode::None;
            lod_pipelines_[b][c] = device.create_pipeline(pd);
        }
    }
    sampler_ = device.create_sampler({});

    rhi::PipelineDesc sd;
    sd.vertex.spirv = openbl_shadow_vs;
    sd.pixel.spirv = openbl_shadow_ps;
    sd.vertex_stride = kReceiverFloats * sizeof(float);
    sd.attributes = {{0, rhi::Format::RGB32_Float, 0}, {1, rhi::Format::RGB32_Float, 12}, {2, rhi::Format::RG32_Float, 24}};
    sd.texture_count = 5; // Each light's depth map, the blob (Simple), and a glowing face's own texture.
    sd.push_constant_size = sizeof(ShadowPushConstants);
    sd.shader_data = true;
    sd.cull = rhi::CullMode::None;
    sd.depth_write = false;
    sd.blend = rhi::BlendMode::Modulate;
    shadow_pipeline_ = device.create_pipeline(sd);
    // On other characters: their vertices skinned (position, normal, bones, weights).
    sd.vertex.spirv = openbl_shadow_skinned_vs;
    sd.vertex_entry = "vs_skinned";
    sd.vertex_stride = sizeof(Vertex);
    sd.attributes = {{0, rhi::Format::RGB32_Float, 0},
                     {2, rhi::Format::RGB32_Float, 20},
                     {3, rhi::Format::RGBA16_UInt, 32},
                     {4, rhi::Format::RGBA8_UNorm, 40},
                     {5, rhi::Format::R32_Float, 44},
                     {6, rhi::Format::R32_Float, 48}};
    shadow_skinned_pipeline_ = device.create_pipeline(sd);
    // On prop entities: PropRenderer's vertices (position, normal).
    sd.vertex.spirv = openbl_shadow_model_vs;
    sd.vertex_entry = "vs_model";
    sd.vertex_stride = 48;
    sd.attributes = {{0, rhi::Format::RGB32_Float, 0}, {1, rhi::Format::RGB32_Float, 20}};
    shadow_model_pipeline_ = device.create_pipeline(sd);
    // A model panel's picture (the inventory's, the character screen's) is
    // drawn at one sample: made ready now, not as the screen first opens.
    for (const auto& by_cull : pipelines_) {
        for (const auto& p : by_cull) {
            device.prepare_variant(*p, 1);
        }
    }
    device.prepare_variant(*overlay_modulate_, 1);
    rhi::SamplerDesc clamped;
    clamped.address = rhi::AddressMode::Clamp;
    clamped.max_anisotropy = 1.0f;
    shadow_sampler_ = device.create_sampler(clamped);

    options_ = options;
    // Their models' vertices made on every thread first, for add_character
    // to finish in the map's order.
    std::vector<std::string> paths;
    for (const auto& e : bsp.entities) {
        if (auto path = character_model(e)) {
            paths.push_back(std::move(*path));
        }
    }
    prepare_models(paths);
    for (const auto& e : bsp.entities) {
        add_character(static_cast<std::int32_t>(&e - bsp.entities.data()), e);
    }
    prepared_.clear();
    stats_.instances = instances_.size();
}

std::optional<ModelLibrary::SequenceRef> CharacterRenderer::pick_idle(Instance& inst) {
    const auto idles = library_.find_sequences(inst.path, [](const formats::MdlSequence& s) {
        return formats::iequals(s.activity_name, "ACT_IDLE");
    });
    std::optional<ModelLibrary::SequenceRef> pick;
    if (!idles.empty()) {
        std::vector<int> weights;
        for (const auto& ref : idles) {
            weights.push_back(ref.file->sequences[ref.sequence].activity_weight);
        }
        pick = idles[anim::pick_weighted(weights, inst.idle_seed)];
    }
    if (!pick) {
        pick = library_.find_sequence(inst.path, [](const formats::MdlSequence& s) {
            std::string label = formats::normalize_game_path(s.label);
            return label.find("idle") != std::string::npos;
        });
    }
    return pick;
}

std::optional<std::string> CharacterRenderer::character_model(const formats::BspEntity& e) {
    auto cls = e.find("classname");
    auto model_key = e.find("model");
    // NPCs, and the maps' ragdolls (prop_ragdoll: posed by their ragdoll,
    // set_ragdoll, once it is made).
    const bool ragdoll_prop = cls != e.end() && cls->second == "prop_ragdoll";
    if (cls == e.end() || model_key == e.end() || (!cls->second.starts_with("npc_") && !ragdoll_prop) ||
        cls->second.starts_with("npc_maker")) {
        return std::nullopt;
    }
    std::string path = formats::normalize_game_path(model_key->second);
    if (!path.ends_with(".mdl")) {
        return std::nullopt;
    }
    return path;
}

void CharacterRenderer::add_character(std::int32_t entity, const formats::BspEntity& e) {
    auto cls = e.find("classname");
    auto model_key = e.find("model");
    // NPCs, and the maps' ragdolls (prop_ragdoll: posed by their ragdoll,
    // set_ragdoll, once it is made).
    const bool ragdoll_prop = cls != e.end() && cls->second == "prop_ragdoll";
    // The summoned creatures of the targeted disciplines (vampire.dll's
    // activity_copy_prop; the program adds and poses them, game::CopyProps),
    // and their projectiles' models (vdisciplineprojectile: the bolt, the
    // beetle, the bats' return).
    const bool copy_prop = cls != e.end() && (cls->second == "activity_copy_prop" || cls->second == "vdisciplineprojectile");
    if (cls == e.end() || model_key == e.end() ||
        (!cls->second.starts_with("npc_") && !ragdoll_prop && !copy_prop) ||
        cls->second.starts_with("npc_maker")) {
        return;
    }
    // StartHidden: invisible until a script shows it.
    bool hidden = false;
    if (auto h = e.find("StartHidden"); h != e.end() && h->second == "1") {
        const auto name = e.find("targetname");
        hidden = name == e.end() ||
                 std::find(options_.shown.begin(), options_.shown.end(), name->second) == options_.shown.end();
    }
    const std::string path = formats::normalize_game_path(model_key->second);
    if (!path.ends_with(".mdl")) {
        return;
    }
    const Model* model = load_model(path);
    if (!model) {
        return;
    }
    Instance inst;
    inst.model = model;
    if (auto s = e.find("skin"); s != e.end()) {
        inst.skin = static_cast<std::size_t>(std::max(0, std::atoi(s->second.c_str())));
    }
    inst.skin = inst.skin < model->skins.size() ? inst.skin : 0;
    const auto origin = parse_vec3(e, "origin");
    const auto angles = parse_vec3(e, "angles");
    glm::mat4 m = glm::translate(glm::mat4(1.0f), glm::vec3(origin[0], origin[1], origin[2]));
    m = glm::rotate(m, glm::radians(angles[1]), glm::vec3(0, 0, 1));
    if (ragdoll_prop) { // (All three of its angles: a body lies as the map turns it.)
        m = glm::rotate(m, glm::radians(angles[0]), glm::vec3(0, 1, 0));
        m = glm::rotate(m, glm::radians(angles[2]), glm::vec3(1, 0, 0));
    }
    std::memcpy(inst.transform.data(), glm::value_ptr(m), sizeof(inst.transform));
    inst.map_transform = inst.transform;
    light_instance(inst, origin, angles[1]);
    inst.lit_at = origin;
    inst.lit_yaw = angles[1];
    stats_.styled_lighting += inst.styled != nullptr;

    // The requested sequence, else an idle picked by weight (pick_idle).
    apply_flex(inst, {});
    seed_ = seed_ * 1664525u + 1013904223u;
    inst.blink_seed = seed_;
    inst.idle_seed = seed_ ^ 0x5bd1e995u;
    for (const auto& c : model->mdl->flex_controllers) {
        inst.blinks = inst.blinks || (formats::iequals(c.name, "blink") && !model->flexes.empty());
    }
    inst.path = path;
    std::optional<ModelLibrary::SequenceRef> found;
    if (ragdoll_prop) {
        // No idle: its ragdoll poses it.
    } else if (!options_.sequence.empty()) {
        found = library_.find_sequence(path, [&](const formats::MdlSequence& s) {
            return formats::iequals(s.label, options_.sequence) || formats::iequals(s.activity_name, options_.sequence);
        });
    }
    if (!found && !ragdoll_prop) {
        found = pick_idle(inst);
        inst.idling = found.has_value();
    }
    inst.idle = found;
    inst.placed = origin;
    // One with no idle too: a script may have it play what it has (the
    // Unofficial Patch's bats about the player, bats_group_01.mdl, know only
    // fly_in, loop_around and fly_out; they hung in the air in one pose).
    if (!ragdoll_prop && !model->mdl->bones.empty()) {
        inst.player.emplace(model->mdl->bones);
        for (const auto& [name, value] : options_.pose_parameters) {
            inst.player->set_pose_parameter(name, value);
        }
    }
    if (found && inst.player) {
        // Start part-way through so crowds do not move in lockstep.
        inst.player->play(found->file, found->sequence, 0.0f, static_cast<float>(seed_ % 1000) / 1000.0f);
    } else if (!ragdoll_prop) {
        ++stats_.without_sequence;
    }
    inst.skinning = formats::mdl_skinning_matrices(
        model->mdl->bones, formats::mdl_bind_transforms(model->mdl->bones));
    inst.posed = !inst.player;
    start_cloth(inst);
    stats_.with_cloth += !inst.cloth.empty();
    for (const Mesh& mesh : model->skins[inst.skin]) {
        inst.envmapped = inst.envmapped || mesh.material->envmap;
        inst.has_translucent = inst.has_translucent || mesh.material->translucent;
    }
    stats_.with_envmap += inst.envmapped;
    // A person-sized box at the origin, for the leaves it stands in.
    inst.leaves = formats::leaves_in_box(bsp_, {origin[0] - 16, origin[1] - 16, origin[2]},
                                         {origin[0] + 16, origin[1] + 16, origin[2] + 72});
    // Generous, for animation and cloth reaching out of the standing box.
    inst.mins = {origin[0] - 48, origin[1] - 48, origin[2] - 16};
    inst.maxs = {origin[0] + 48, origin[1] + 48, origin[2] + 96};
    if (inst.envmapped) {
        inst.cubemap = materials_.nearest_cubemap({origin[0], origin[1], origin[2] + kLightingHeight});
    }
    inst.entity = entity;
    inst.hidden = hidden;
    instances_.push_back(std::move(inst));
    stats_.instances = instances_.size();
}

void CharacterRenderer::set_model(std::int32_t entity, const std::string& model_path) {
    const std::string path = formats::normalize_game_path(model_path);
    if (!path.ends_with(".mdl")) {
        return;
    }
    for (std::size_t i = 0; i < instances_.size(); ++i) {
        Instance& inst = instances_[i];
        if (inst.entity != entity || inst.owner) {
            continue;
        }
        if (inst.path == path) {
            return;
        }
        const Model* model = load_model(path);
        if (!model) {
            return;
        }
        inst.model = model;
        inst.path = path;
        inst.skin = inst.skin < model->skins.size() ? inst.skin : 0;
        inst.flex_deltas.clear();
        inst.gaze_up.clear();
        inst.blinks = inst.blinking = false;
        inst.blink_start = -1.0f;
        for (const auto& c : model->mdl->flex_controllers) {
            inst.blinks = inst.blinks || (formats::iequals(c.name, "blink") && !model->flexes.empty());
        }
        apply_flex(inst, inst.face);
        // Its pose from the new bones; the sequence the simulation asks for
        // (or an idle) played again on them at the next update.
        inst.player.reset();
        inst.idle = pick_idle(inst);
        if (!model->mdl->bones.empty()) {
            inst.player.emplace(model->mdl->bones);
            for (const auto& [name, value] : options_.pose_parameters) {
                inst.player->set_pose_parameter(name, value);
            }
            inst.player->set_pose_parameter("move_yaw", inst.move_yaw);
            for (const auto& [name, value] : inst.poses) {
                inst.player->set_pose_parameter(name, value);
            }
            if (inst.idle) {
                inst.player->play(inst.idle->file, inst.idle->sequence, 0.0f);
            }
        }
        // (A flag, not the played number set one past the wanted one: the
        // numbers are the program's stamps, and the next asked for could be
        // that very one. A model
        // set before its first sequence, wanted 0, took 1 for played, and
        // la_malkavian_2's first croucher, given the map's stalker.mdl and
        // then the crouching woman's, was asked for stamp 1, her madness,
        // so she stood in idle01 for good.)
        inst.replay = true;
        inst.held = false;
        inst.layers_added.clear(); // Its gestures added again on the new bones.
        inst.layer_events.clear();
        inst.ragdoll.clear();
        inst.skinning = formats::mdl_skinning_matrices(
            model->mdl->bones, formats::mdl_bind_transforms(model->mdl->bones));
        inst.posed = !inst.player;
        inst.cloth_time.reset();
        start_cloth(inst);
        inst.envmapped = inst.has_translucent = false;
        for (const Mesh& mesh : model->skins[inst.skin]) {
            inst.envmapped = inst.envmapped || mesh.material->envmap;
            inst.has_translucent = inst.has_translucent || mesh.material->translucent;
        }
        if (inst.envmapped && !inst.cubemap) {
            inst.cubemap = materials_.nearest_cubemap({inst.placed[0], inst.placed[1], inst.placed[2] + kLightingHeight});
        }
        inst.event_file = nullptr;
        inst.event_sequence = 0;
        inst.event_cycle = 0;
        // What it holds, fitted to the new bones.
        std::vector<std::tuple<std::string, Instance::Slot, std::optional<float>>> held;
        for (const Instance& w : instances_) {
            if (w.owner && *w.owner == i) {
                held.emplace_back(w.path, w.slot, w.burn_start);
            }
        }
        for (const auto& [weapon, slot, burn] : held) {
            if (Instance* now = attach_weapon(i, weapon, slot); now && burn) {
                now->burn_start = burn;
            }
        }
        return;
    }
}

CharacterRenderer::~CharacterRenderer() = default;

std::unique_ptr<rhi::BindGroup>
CharacterRenderer::material_group(std::span<const rhi::Texture* const> textures,
                                  std::span<const rhi::Texture* const> self) const {
    std::array<const rhi::Texture*, 6 + kLampMaps + kSelfMaps> all{};
    std::copy_n(textures.begin(), std::min<std::size_t>(textures.size(), 6), all.begin());
    std::copy(lamp_maps_.begin(), lamp_maps_.end(), all.begin() + 6);
    for (std::size_t k = 0; k < kSelfMaps; ++k) {
        all[6 + kLampMaps + k] = k < self.size() && self[k] ? self[k] : materials_.white();
    }
    return device_.create_bind_group(*pipelines_[0][0], *sampler_, all);
}

void CharacterRenderer::light_instance(Instance& inst, const formats::Vec3& origin, float yaw) {
    light_instance_at(inst, {origin[0], origin[1], origin[2] + kLightingHeight}, yaw);
}

void CharacterRenderer::show_lighting(Instance& inst) {
    inst.shown.set(inst.lighting);
    inst.shown_world = inst.lit_world;
}

void CharacterRenderer::light_instance_at(Instance& inst, const formats::Vec3& point, float yaw) {
    // With Model Lighting the cube lies along the world's axes (draw_instance
    // gives the shader the model's turn), else along the model's.
    const glm::mat4 m = eased_lighting_ ? glm::mat4(1.0f)
                                        : glm::rotate(glm::mat4(1.0f), glm::radians(yaw), glm::vec3(0, 0, 1));
    std::array<std::array<float, 3>, 3> rotation{};
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) {
            rotation[static_cast<std::size_t>(r)][static_cast<std::size_t>(k)] = m[k][r];
        }
    }
    constexpr float kReach = 56.0f; // A standing body and its arms, from the point 40 units up.
    LightingInputs inputs = lighting_->gather(point, rotation, kReach);
    inst.lighting = resolve(inputs, lighting_->default_styles());
    inst.styled.reset();
    if (inputs.styled()) {
        inst.styled = std::make_unique<StyledLighting>(StyledLighting{std::move(inputs), lighting_->default_styles()});
    }
    inst.lit_world = eased_lighting_;
    // Drawn by it at once when first lit and after a jump (a teleport, a
    // scene's cut); else update() eases to it.
    constexpr float kJump = 96.0f;
    const bool jumped = !inst.lit_point || std::hypot(point[0] - (*inst.lit_point)[0], point[1] - (*inst.lit_point)[1],
                                                      point[2] - (*inst.lit_point)[2]) > kJump;
    inst.lit_point = point;
    if (jumped || !eased_lighting_) {
        show_lighting(inst);
    }
}

formats::Vec3 CharacterRenderer::posed_center(const Instance& inst) {
    formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    const auto take = [&](const std::array<float, 3>& p) {
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], p[k]);
            hi[k] = std::max(hi[k], p[k]);
        }
    };
    const formats::MdlFile& mdl = *inst.model->mdl;
    if (!mdl.hitbox_sets.empty()) {
        for (const formats::MdlHitbox& box : mdl.hitbox_sets[0].hitboxes) {
            if (box.bone < 0 || static_cast<std::size_t>(box.bone) >= mdl.bones.size()) {
                continue;
            }
            for (int corner = 0; corner < 8; ++corner) {
                take(point_at(inst, static_cast<std::size_t>(box.bone),
                              {(corner & 1) ? box.max[0] : box.min[0], (corner & 2) ? box.max[1] : box.min[1],
                               (corner & 4) ? box.max[2] : box.min[2]}));
            }
        }
    }
    if (lo[0] > hi[0]) { // No hitboxes: its bones'.
        for (std::size_t b = 0; b < mdl.bones.size(); ++b) {
            take(bone_at(inst, b));
        }
    }
    if (lo[0] > hi[0]) {
        const auto& t = inst.transform;
        return {t[12], t[13], t[14] + kLightingHeight};
    }
    return {(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
}

void CharacterRenderer::reset_cloth() {
    for (Instance& inst : instances_) {
        if (inst.model) {
            start_cloth(inst);
        }
    }
}

void CharacterRenderer::start_cloth(Instance& inst) const {
    inst.cloth.clear();
    inst.cloth_data.clear();
    inst.cloth_time.reset();
    // Made again from the skinning at the first update (cloth_time is empty).
    for (const ClothPiece& piece : inst.model->cloth) {
        if (!cloth_) {
            break;
        }
        inst.cloth.emplace_back(*piece.cloth, world_particles(inst.skinning, rows_of(inst.transform), piece.particles));
    }
}

void CharacterRenderer::pose_chains(Instance& inst, std::vector<formats::MdlMatrix>& bones, float time) {
    const formats::MdlFile& mdl = *inst.model->mdl;
    if (mdl.bone_chains.empty()) {
        inst.chains.reset();
        return;
    }
    if (!inst.chains || inst.chains_model != inst.model) {
        inst.chains.emplace(mdl);
        inst.chains_model = inst.model;
        inst.chains_placed.reset();
    }
    // Settled anew as it jumps more than 50 units or turns more than 60
    // degrees (client.dll 0x10094e40, between network updates; here between
    // frames).
    const auto& t = inst.transform;
    const std::array<float, 4> placed{t[12], t[13], t[14], glm::degrees(std::atan2(t[1], t[0]))};
    if (const auto& was = inst.chains_placed) {
        const float dx = placed[0] - (*was)[0], dy = placed[1] - (*was)[1], dz = placed[2] - (*was)[2];
        const float turned = std::abs(std::remainder(placed[3] - (*was)[3], 360.0f));
        if (dx * dx + dy * dy + dz * dz > 2500.0f || turned > 60.0f) {
            inst.chains->reset();
        }
    }
    inst.chains_placed = placed;
    // The ground: its origin, its feet (bc_ground: the bottom of its box in
    // the world, which a standing character's origin is).
    inst.chains->update(time, inst.chains_off, bones, rows_of(t), t[14]);
}

void CharacterRenderer::set_view_model(const std::optional<ViewModel>& view, float time) {
    if (!view || view->model.empty()) {
        if (view_) {
            instances_[view_->instance].hidden = true;
        }
        return;
    }
    if (!view_ || view_->model != view->model) {
        const Model* model = load_model(formats::normalize_game_path(view->model));
        if (!model) {
            if (view_) {
                instances_[view_->instance].hidden = true;
            }
            return;
        }
        Instance inst;
        inst.model = model;
        inst.player.emplace(model->mdl->bones);
        inst.skinning = formats::mdl_skinning_matrices(
            model->mdl->bones, formats::mdl_bind_transforms(model->mdl->bones));
        for (const Mesh& mesh : model->skins[inst.skin]) {
            inst.envmapped = inst.envmapped || mesh.material->envmap;
            inst.has_translucent = inst.has_translucent || mesh.material->translucent;
        }
        inst.hidden = true; // Unseen until now (resumed below as it is).
        ViewState state;
        state.model = view->model;
        if (view_) {
            state.instance = view_->instance;
            instances_[state.instance] = std::move(inst);
        } else {
            state.instance = instances_.size();
            instances_.push_back(std::move(inst));
        }
        view_ = std::move(state);
    }
    if (view_->hands != view->hands) {
        view_->hands = view->hands;
        attach_weapon(view_->instance, view->hands);
    }
    ViewState& state = *view_;
    Instance& inst = instances_[state.instance];
    const bool unseen = inst.hidden; // Not drawn last frame (third person, another gun's).
    inst.hidden = view->hidden;
    inst.alpha = view->alpha;
    inst.kindred = player_kindred_;
    const formats::Vec3& eye = view->eye;
    glm::mat4 m = glm::translate(glm::mat4(1.0f), glm::vec3(eye[0], eye[1], eye[2]));
    m = glm::rotate(m, glm::radians(view->yaw), glm::vec3(0, 0, 1));
    m = glm::rotate(m, glm::radians(view->pitch), glm::vec3(0, 1, 0));
    m = glm::scale(m, glm::vec3(1.0f, view->lateral_scale, view->lateral_scale));
    std::memcpy(inst.transform.data(), glm::value_ptr(m), sizeof(inst.transform));
    inst.map_transform = inst.transform;
    inst.leaves = formats::leaves_in_box(bsp_, {eye[0] - 16, eye[1] - 16, eye[2] - 16}, {eye[0] + 16, eye[1] + 16, eye[2] + 16});
    inst.mins = {eye[0] - 48, eye[1] - 48, eye[2] - 48};
    inst.maxs = {eye[0] + 48, eye[1] + 48, eye[2] + 48};
    const float dx = eye[0] - state.lit_at[0], dy = eye[1] - state.lit_at[1], dz = eye[2] - state.lit_at[2];
    if (dx * dx + dy * dy + dz * dz > 16.0f || inst.lit_world != eased_lighting_) {
        light_instance(inst, {eye[0], eye[1], eye[2] - kLightingHeight}, view->yaw);
        state.lit_at = eye;
        if (inst.envmapped) {
            inst.cubemap = materials_.nearest_cubemap(eye);
        }
    }
    const auto play = [&](const std::string& activity, float from) {
        const auto found = library_.find_sequence(state.model, [&](const formats::MdlSequence& s) {
            return formats::iequals(s.activity_name, activity);
        });
        if (found) {
            inst.player->play(found->file, found->sequence, from);
        }
        return found.has_value();
    };
    bool started = false;
    float from = time; // When what starts now began.
    if (view->activity != state.activity || view->restart != state.restart) {
        state.activity = view->activity;
        state.restart = view->restart;
        // From when it began: the reload begun in third person is as far
        // along as its sound, not started over.
        from = view->started >= 0.0f && view->started < time ? view->started : time;
        if (play(view->activity, from)) {
            state.idling = false;
            inst.player->set_rate(from, view->rate);
            if (const auto now = inst.player->current(); now && !now->looping && inst.player->cycle(time) >= 1.0f) {
                state.idling = true; // Over while unseen: its idle.
                play(view->idle, time);
                from = time;
            }
        } else {
            state.idling = play(view->idle, time);
            from = time;
        }
        started = true;
        // Resumed unseen: what it passed (a shot's flash and shell) is not played.
        if (const auto now = inst.player->current(); now && unseen && from < time) {
            inst.event_file = now->file;
            inst.event_sequence = now->sequence;
            inst.event_start = now->start;
            inst.event_cycle = inst.player->cycle(time);
        }
    } else if (!state.idling && inst.player->cycle(time) >= 1.0f) {
        state.idling = true; // Done: its idle.
        play(view->idle, time);
        started = true;
    }
    // The hands (models/hands/..., the player's second view model) play the
    // sequence of the activity the weapon's table makes of the view model's
    // (SendWeaponAnim, vampire.dll 0x10253390: ACT_VM_RELOAD_GLOCK for the
    // Brokk's ACT_VM_RELOAD), from the same time; they move the bones the
    // view model has none of (the Brokk's has twelve: the left arm that
    // brings the new clip is the hands' own; the lockpick's has the right
    // arm only, the left hand lying flat on the door in footage of the
    // original). Without that activity, the hands' sequence of the view
    // model's sequence's name (the lockpick's v_lockpicks_atk).
    Instance* hands = nullptr;
    for (Instance& h : instances_) {
        if (h.owner && *h.owner == state.instance && h.slot == Instance::Slot::Weapon && h.model && h.model->mdl) {
            hands = &h;
            break;
        }
    }
    if (hands && started) {
        std::optional<ModelLibrary::SequenceRef> copy;
        if (const std::string& own = state.idling ? view->hands_idle : view->hands_activity; !own.empty()) {
            copy = library_.find_sequence(hands->path, [&](const formats::MdlSequence& s) {
                return formats::iequals(s.activity_name, own);
            });
        }
        if (const auto now = inst.player->current();
            !copy && now && now->file && now->sequence < now->file->sequences.size()) {
            const std::string& label = now->file->sequences[now->sequence].label;
            copy = library_.find_sequence(hands->path, [&](const formats::MdlSequence& s) {
                return formats::iequals(s.label, label);
            });
        }
        if (copy) {
            if (!hands->player) {
                hands->player.emplace(hands->model->mdl->bones);
            }
            hands->player->play(copy->file, copy->sequence, from);
        } else {
            hands->player.reset();
        }
    }
    if (started || state.rate != view->rate) {
        state.rate = view->rate;
        const float at = started ? from : time;
        inst.player->set_rate(at, view->rate);
        if (hands && hands->player) {
            hands->player->set_rate(at, view->rate);
        }
    }
}

void CharacterRenderer::set_player_body(const std::optional<PlayerBody>& body, float time) {
    // Where its capsule stands in the others' cloth (in first person too).
    cloth_player_.reset();
    if (body) {
        cloth_player_.emplace(body->feet, body->yaw);
    }
    cloth_held_ = body ? body->held : -1;
    if (!body || body->model.empty()) {
        if (player_) {
            instances_[player_->instance].hidden = true;
            instances_[player_->instance].extra_models.clear(); // (Not posed while unseen.)
        }
        return;
    }
    if (!player_ || player_->model != body->model) {
        const Model* model = load_model(body->model);
        if (!model) {
            if (player_) {
                instances_[player_->instance].hidden = true;
            }
            return;
        }
        Instance inst;
        inst.model = model;
        inst.player.emplace(model->mdl->bones);
        inst.skinning = formats::mdl_skinning_matrices(
            model->mdl->bones, formats::mdl_bind_transforms(model->mdl->bones));
        start_cloth(inst);
        for (const Mesh& mesh : model->skins[inst.skin]) {
            inst.envmapped = inst.envmapped || mesh.material->envmap;
            inst.has_translucent = inst.has_translucent || mesh.material->translucent;
        }
        PlayerState state;
        state.model = body->model;
        // What it holds besides the weapon (an ornament, a burning body's
        // skeleton), fitted to the new bones below.
        std::vector<std::tuple<std::string, Instance::Slot, std::optional<float>>> held;
        if (player_) {
            state.instance = player_->instance;
            state.twin = player_->twin;
            state.twin_model = player_->twin_model;
            state.twin_sequence = player_->twin_sequence;
            state.twin_restart = player_->twin_restart;
            // A body burning to ash goes on burning in its new shape (the
            // war form's change finished as the player dies).
            inst.burn_start = instances_[state.instance].burn_start;
            inst.burn_fade = instances_[state.instance].burn_fade;
            for (const Instance& w : instances_) {
                if (w.owner && *w.owner == state.instance && w.slot != Instance::Slot::Weapon) {
                    held.emplace_back(w.path, w.slot, w.burn_start);
                }
            }
            instances_[state.instance] = std::move(inst);
        } else {
            state.instance = instances_.size();
            instances_.push_back(std::move(inst));
        }
        player_ = std::move(state);
        // Lit below where it can be, so the first placing lights it.
        player_->lit_at = {0.0f, 0.0f, -1e9f};
        // What it holds, asked for before the body was there (wielded in
        // first person, the body not yet seen) or posed on another model.
        for (const auto& [path, slot, burn] : held) {
            if (Instance* now = attach_weapon(player_->instance, path, slot); now && burn) {
                now->burn_start = burn;
            }
        }
        attach_weapon(player_->instance, player_weapon_);
    }
    PlayerState& state = *player_;
    Instance& inst = instances_[state.instance];
    inst.shadow_only = body->alpha <= 0.0f && body->shadow_only;
    inst.hidden = body->alpha <= 0.0f && !inst.shadow_only;
    inst.alpha = body->alpha;
    inst.kindred = player_kindred_;
    inst.flinches = body->flinches; // (Given to its player in update.)
    const formats::Vec3& feet = body->feet;
    glm::mat4 m = glm::translate(glm::mat4(1.0f), glm::vec3(feet[0], feet[1], feet[2]));
    m = glm::rotate(m, glm::radians(body->yaw), glm::vec3(0, 0, 1));
    std::memcpy(inst.transform.data(), glm::value_ptr(m), sizeof(inst.transform));
    inst.map_transform = inst.transform;
    // In a cinematic its box follows its posed bones (fit_to_pose, in
    // update), as a scene's actors' do, and it is always posed; else round
    // its feet.
    inst.extra_models = body->extra_models;
    if (inst.extra_models.empty()) {
        inst.leaves = formats::leaves_in_box(bsp_, {feet[0] - 16, feet[1] - 16, feet[2]}, {feet[0] + 16, feet[1] + 16, feet[2] + 72});
        inst.mins = {feet[0] - 48, feet[1] - 48, feet[2] - 16};
        inst.maxs = {feet[0] + 48, feet[1] + 48, feet[2] + 96};
        inst.fitted_mins = {1e30f, 1e30f, 1e30f}; // (Fitted afresh in the next cinematic.)
        inst.fitted_maxs = {-1e30f, -1e30f, -1e30f};
    }
    // Lit again as it moves or turns (sampling the lighting traces rays).
    const float dx = feet[0] - state.lit_at[0], dy = feet[1] - state.lit_at[1], dz = feet[2] - state.lit_at[2];
    // (A reading along the world's axes holds through a turn.)
    const float turned = inst.lit_world ? 0.0f : std::abs(std::remainder(body->yaw - state.lit_yaw, 360.0f));
    if (!inst.cinematic &&
        (dx * dx + dy * dy + dz * dz > 16.0f || turned > 5.0f || inst.lit_world != eased_lighting_)) {
        light_instance(inst, feet, body->yaw);
        state.lit_at = feet;
        state.lit_yaw = body->yaw;
        if (inst.envmapped) {
            inst.cubemap = materials_.nearest_cubemap({feet[0], feet[1], feet[2] + kLightingHeight});
        }
    }
    if (body->sequence != state.sequence || body->restart != state.restart || body->extra_models != state.extra_models) {
        const auto accept = [&](const formats::MdlSequence& s) {
            return formats::iequals(s.label, body->sequence) || formats::iequals(s.activity_name, body->sequence);
        };
        auto found = library_.find_sequence(body->model, accept);
        // Else a cinematic's extra models, in order, as for its actors
        // (update): sp_ninesintro's puppet plays entire_scene from them.
        bool scene = false;
        for (std::size_t x = 0; !found && x < body->extra_models.size(); ++x) {
            found = library_.find_sequence(body->extra_models[x], accept);
            if (found) {
                inst.player->rename_bones(found->file.get(), body->rename_from, body->rename_to);
                scene = true;
            }
        }
        if (found) {
            const formats::MdlSequence& seq = found->file->sequences[found->sequence];
            // Locomotion: a loop whose root motion really travels (not the
            // rounding left in a stationary loop, such as a flying
            // knockback's, 0.0000009 units/s, which would play at 4x). A
            // scene's plays at its own rate, its travel in the pose.
            const bool moving = !scene && (seq.flags & formats::sequence_flags::Looping) &&
                                anim::sequence_ground_speed(*found->file, seq) > 5.0f;
            // Walking into running (and back) keeps the step it was on.
            const float cycle = moving && state.moving ? inst.player->cycle(time) : 0.0f;
            inst.player->play(found->file, found->sequence, time, cycle);
            state.moving = moving;
        }
        inst.cinematic = found && scene; // Lit where the body is (update).
        state.sequence = body->sequence;
        state.restart = body->restart;
        state.extra_models = body->extra_models;
    }
    inst.player->set_pose_parameter("move_yaw", body->move_yaw);
    inst.player->set_pose_parameter("aim_yaw", 0.0f);
    inst.player->set_pose_parameter("aim_pitch", body->aim_pitch);
    // Moving sequences keep their feet on the ground: they play as fast as
    // the body moves over their own ground speed, the speed of the way the
    // blend steps now (the forward walk's, not the backward one that comes
    // first in the blend: that made the walk play 2.6 times too fast).
    const float ground = state.moving ? inst.player->ground_speed() : 0.0f;
    // (vampire.dll 0x10164637: the speed over the sequence's own, not
    // clamped.)
    inst.player->set_rate(time, state.moving && ground > 0.0f && body->speed > 0.0f ? body->speed / ground : body->rate);
    // The layer over it (the gun's reload or shot): the player's overlay layer
    // (vampire.dll 0x1015fbb0, advanced at 0x10098830), placed by its start
    // whenever it is first seen, so the third-person body is as far through
    // the reload as the view model and the sound are. A layer gone (or not
    // found) ends at once.
    if (body->layer != state.layer || body->layer_start != state.layer_start) {
        state.layer = body->layer;
        state.layer_start = body->layer_start;
        std::optional<ModelLibrary::SequenceRef> found;
        if (!body->layer.empty()) {
            found = library_.find_sequence(body->model, [&](const formats::MdlSequence& s) {
                return formats::iequals(s.activity_name, body->layer) || formats::iequals(s.label, body->layer);
            });
        }
        if (found) {
            inst.player->gesture(found->file, found->sequence, body->layer_start, body->layer_seconds);
        } else {
            inst.player->end_gesture(time, 0.0f);
        }
    }

    // The double of a change of shape: where the body is, lit as it is,
    // playing the same sequence of its own model; the body fading out as it
    // fades in (client.dll's render fx 30 and 31: 255 to 0 and 0 to 255
    // over the change, 0x100a17a5 and 0x100a17e4).
    state.morphing = false;
    if (!body->morph_model.empty()) {
        if (!state.twin || state.twin_model != body->morph_model) {
            if (const Model* model = load_model(body->morph_model)) {
                Instance twin;
                twin.model = model;
                twin.player.emplace(model->mdl->bones);
                twin.skinning = formats::mdl_skinning_matrices(
                    model->mdl->bones,
                    formats::mdl_bind_transforms(model->mdl->bones));
                start_cloth(twin);
                for (const Mesh& mesh : model->skins[twin.skin]) {
                    twin.envmapped = twin.envmapped || mesh.material->envmap;
                    twin.has_translucent = twin.has_translucent || mesh.material->translucent;
                }
                if (state.twin) {
                    instances_[*state.twin] = std::move(twin);
                } else {
                    state.twin = instances_.size();
                    instances_.push_back(std::move(twin)); // (Moves the instances: none is held here past it.)
                }
                state.twin_model = body->morph_model;
                state.twin_sequence.clear();
            }
        }
        if (state.twin && state.twin_model == body->morph_model) {
            const float morph = std::clamp(body->morph, 0.0f, 1.0f);
            Instance& own = instances_[state.instance];
            Instance& twin = instances_[*state.twin];
            twin.transform = own.transform;
            twin.map_transform = own.map_transform;
            twin.leaves = own.leaves;
            twin.mins = own.mins;
            twin.maxs = own.maxs;
            twin.lighting = own.lighting;
            twin.shown = own.shown;
            twin.lit_world = own.lit_world;
            twin.shown_world = own.shown_world;
            twin.cubemap = twin.envmapped ? materials_.nearest_cubemap({feet[0], feet[1], feet[2] + kLightingHeight})
                                          : nullptr;
            twin.alpha = body->alpha * morph;
            twin.hidden = twin.alpha <= 0.0f;
            own.alpha = body->alpha * (1.0f - morph);
            own.hidden = own.alpha <= 0.0f;
            if (body->sequence != state.twin_sequence || body->restart != state.twin_restart) {
                const auto found = library_.find_sequence(body->morph_model, [&](const formats::MdlSequence& s) {
                    return formats::iequals(s.label, body->sequence) || formats::iequals(s.activity_name, body->sequence);
                });
                if (found) {
                    twin.player->play(found->file, found->sequence, time, 0.0f);
                }
                state.twin_sequence = body->sequence;
                state.twin_restart = body->restart;
            }
            twin.player->set_rate(time, body->rate);
            state.morphing = true;
            state.morph = morph;
        }
    }
    if (!state.morphing && state.twin) {
        instances_[*state.twin].hidden = true;
    }
}

const std::shared_ptr<const CharacterRenderer::ReceiverSources>& CharacterRenderer::receiver_sources() {
    if (receiver_sources_) {
        return receiver_sources_;
    }
    auto from = std::make_shared<ReceiverSources>();
    from->props = receiver_props_;
    from->surfaces.resize(bsp_.texdatas.size());
    std::vector<bool> seen(bsp_.texdatas.size());
    for (std::size_t f = 0; f < bsp_.faces.size(); ++f) {
        const formats::BspFace& face = bsp_.faces[f];
        if (face.dispinfo >= 0) {
            from->disp_faces.push_back(f);
        }
        if (face.texinfo >= bsp_.texinfos.size()) {
            continue;
        }
        const formats::BspTexInfo& ti = bsp_.texinfos[face.texinfo];
        if ((ti.flags & kNoReceiver) != 0 || ti.texdata < 0 || static_cast<std::size_t>(ti.texdata) >= seen.size() ||
            seen[static_cast<std::size_t>(ti.texdata)]) {
            continue;
        }
        const auto at = static_cast<std::size_t>(ti.texdata);
        seen[at] = true;
        const RenderMaterial& m = materials_.material(bsp_.texdatas[at].material);
        from->surfaces[at].takes = !(m.skip || m.translucent || m.water || m.unlit || m.alpha_test || (m.self_illum && !m.base));
        from->surfaces[at].glowing = m.self_illum ? m.base : nullptr;
    }
    receiver_sources_ = std::move(from);
    return receiver_sources_;
}

CharacterRenderer::GatheredReceivers CharacterRenderer::gather_receivers(const formats::BspFile& bsp,
                                                                         const ReceiverSources& from,
                                                                         const formats::Vec3& feet) {
    GatheredReceivers g;
    // Round the feet, less far below them than above (walls and ceilings
    // take the shadows of lights below the character).
    g.mins = {feet[0] - kShadowReach, feet[1] - kShadowReach, feet[2] - 64.0f};
    g.maxs = {feet[0] + kShadowReach, feet[1] + kShadowReach, feet[2] + kShadowReach};
    std::map<const rhi::Texture*, std::vector<float>> glowing;
    g.vertices = shadow_receivers(bsp, from.surfaces, g.mins, g.maxs, from.disp_faces, from.props, glowing);
    g.index_count = static_cast<std::uint32_t>(g.vertices.size() / kReceiverFloats);
    for (const auto& [texture, own] : glowing) {
        if (!own.empty()) {
            g.glowing.push_back({texture, static_cast<std::uint32_t>(g.vertices.size() / kReceiverFloats),
                                 static_cast<std::uint32_t>(own.size() / kReceiverFloats)});
            g.vertices.insert(g.vertices.end(), own.begin(), own.end());
        }
    }
    g.indices.resize(g.vertices.size() / kReceiverFloats);
    for (std::size_t i = 0; i < g.indices.size(); ++i) {
        g.indices[i] = static_cast<std::uint32_t>(i);
    }
    g.leaves = formats::leaves_in_box(bsp, g.mins, g.maxs);
    return g;
}

std::unique_ptr<CharacterRenderer::ShadowReceivers> CharacterRenderer::make_receivers(const GatheredReceivers& g) {
    if (g.vertices.empty()) {
        return nullptr;
    }
    auto r = std::make_unique<ShadowReceivers>();
    r->vertices = device_.create_buffer({g.vertices.size() * sizeof(float), rhi::BufferUsage::Vertex},
                                        std::as_bytes(std::span(g.vertices)));
    r->indices = device_.create_buffer({g.indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                       std::as_bytes(std::span(g.indices)));
    r->index_count = g.index_count;
    r->glowing = g.glowing;
    r->leaves = g.leaves;
    r->mins = g.mins;
    r->maxs = g.maxs;
    return r;
}

const rhi::Texture* CharacterRenderer::blob_texture() {
    if (!blob_) {
        blob_ = materials_.texture("materials/engine/simpleshadow");
        if (!blob_) {
            blob_ = materials_.black();
        }
    }
    return blob_;
}

// The posed body as capsules, for its ambient shadow (render/body_shade.hpp).
void CharacterRenderer::take_body(const Instance& inst, Shadow& s) {
    s.body.clear();
    s.body_dark = 0.0f;
    // What it holds is no body of its own, and stands where the body does.
    if (inst.owner || !inst.posed || !inst.model || !inst.model->mdl || inst.model->mdl->hitbox_sets.empty()) {
        return;
    }
    const formats::MdlFile& mdl = *inst.model->mdl;
    for (const formats::MdlHitbox& box : mdl.hitbox_sets.front().hitboxes) {
        if (box.bone < 0 || static_cast<std::size_t>(box.bone) >= mdl.bones.size()) {
            continue;
        }
        const auto at = [&](float x, float y, float z) {
            const std::array<float, 3> p = point_at(inst, static_cast<std::size_t>(box.bone), {x, y, z});
            return glm::vec3(p[0], p[1], p[2]);
        };
        const float x = 0.5f * (box.min[0] + box.max[0]), y = 0.5f * (box.min[1] + box.max[1]),
                    z = 0.5f * (box.min[2] + box.max[2]);
        const glm::vec3 middle = at(x, y, z);
        s.body.push_back(body_capsule(
            middle, {at(box.max[0], y, z) - middle, at(x, box.max[1], z) - middle, at(x, y, box.max[2]) - middle}));
    }
    if (s.body.size() > kBodyCapsules) {
        std::stable_sort(s.body.begin(), s.body.end(), [](const BodyCapsule& a, const BodyCapsule& b) {
            return a.radius * (glm::length(a.b - a.a) + a.radius) > b.radius * (glm::length(b.b - b.a) + b.radius);
        });
        s.body.resize(kBodyCapsules);
    }
    if (s.body.empty()) {
        return;
    }
    glm::vec3 lo(1e30f), hi(-1e30f);
    for (const BodyCapsule& c : s.body) {
        lo = glm::min(lo, glm::min(c.a, c.b));
        hi = glm::max(hi, glm::max(c.a, c.b));
    }
    s.body_mins = {lo.x, lo.y, lo.z};
    s.body_maxs = {hi.x, hi.y, hi.z};
    s.body_dark = kContactShadow * std::clamp(inst.alpha, 0.0f, 1.0f) *
                  (inst.burn_start ? std::clamp(inst.burn_fade, 0.0f, 1.0f) : 1.0f);
}

std::size_t CharacterRenderer::body_rows(const Shadow& s, std::vector<float>& data) {
    if (s.body.empty() || s.body_dark <= 0.0f) {
        return 0;
    }
    data.resize(kBodyFloats, 0.0f);
    const glm::vec3 lo(s.body_mins[0], s.body_mins[1], s.body_mins[2]), hi(s.body_maxs[0], s.body_maxs[1], s.body_maxs[2]);
    const glm::vec3 middle = 0.5f * (lo + hi);
    data.insert(data.end(), {middle.x, middle.y, middle.z, 0.5f * glm::length(hi - lo) + kBodyReach, //
                             s.body_dark, 0.0f, 0.0f, 0.0f});
    for (const BodyCapsule& c : s.body) {
        data.insert(data.end(), {c.a.x, c.a.y, c.a.z, c.radius, c.b.x, c.b.y, c.b.z, 0.0f});
    }
    return s.body.size();
}

bool CharacterRenderer::update_shadow(Instance& inst, float time) {
    // Where its body is: the standing box's middle; a ragdoll's, or a
    // scene's actor's, its posed box's (which may be far from its origin).
    const bool ragdolled = !inst.ragdoll.empty() && inst.model && inst.model->mdl &&
                           inst.ragdoll.size() == inst.model->mdl->bones.size();
    const bool posed_away = (ragdolled || inst.cinematic) && inst.posed && inst.model && inst.model->mdl;
    const formats::Vec3 centre = posed_away ? posed_center(inst)
                                            : formats::Vec3{inst.transform[12], inst.transform[13],
                                                            inst.transform[14] + kCharacterCentre};
    const formats::Vec3 ground{centre[0], centre[1], centre[2] - kCharacterCentre};
    // What it falls on is gathered as it is first seen and as it moves, when
    // its turn comes: until it is there, it keeps what it gathered last, and
    // one new has no shadow yet.
    const bool under_way = inst.shadow && inst.shadow->gathering.valid();
    const formats::Vec3 gathered_at = under_way     ? inst.shadow->gathering_at
                                      : inst.shadow ? inst.shadow->gathered_at
                                                    : Shadow{}.gathered_at;
    const float gx = ground[0] - gathered_at[0], gy = ground[1] - gathered_at[1], gz = ground[2] - gathered_at[2];
    bool gather = gx * gx + gy * gy + gz * gz > kShadowRegather * kShadowRegather;
    gather = gather && !under_way; // One at a time; the next once it is there.
    const bool waits = gather && shadow_gathers_left_ <= 0;
    if (waits && !inst.shadow) {
        return false;
    }
    gather = gather && !waits;
    if (!inst.shadow) {
        inst.shadow = std::make_unique<Shadow>();
    }
    Shadow& s = *inst.shadow;
    const float dt = s.time < 0.0f ? -1.0f : std::max(time - s.time, 0.0f); // Below 0: first seen, no easing.
    s.time = time;
    if (gather) {
        --shadow_gathers_left_;
        s.gathering_at = ground;
        s.gathering = std::async(std::launch::async, [&bsp = bsp_, from = receiver_sources(), ground] {
            return gather_receivers(bsp, *from, ground);
        });
    }
    if (s.gathering.valid() &&
        (frame_ <= 1 || s.gathering.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
        const GatheredReceivers gathered = s.gathering.get();
        if (s.receivers) {
            retired_shadows_.emplace_back(RetiredShadow{std::move(s.receivers), nullptr}, draws_);
        }
        s.receivers = make_receivers(gathered);
        s.gathered_at = s.gathering_at;
        for (auto& g : s.glowing) {
            retired_shadows_.emplace_back(RetiredShadow{nullptr, std::move(g)}, draws_);
        }
        s.glowing.clear();
    }
    s.feet = {ground[0], ground[1], ground[2], ragdolled ? 0.0f : kContactShadow};
    take_body(inst, s);

    // Each of its two local lights casts a shadow as dark as that light's
    // share of all the light reaching it, fading in above kShadowMinLight.
    const ModelLighting& lit = inst.lighting;
    float ambient = 0.0f;
    for (const auto& c : lit.cube.color) {
        ambient += luminance(c) / 6.0f;
    }
    const float total = std::max(luminance(lit.arriving[0]) + luminance(lit.arriving[1]) + ambient, 1e-4f);
    std::array<bool, kShadowLights> claimed{};
    for (ShadowLight& l : s.lights) {
        l.target = 0.0f;
        l.self_target = 0.0f;
    }
    for (std::size_t j = 0; j < lit.lights.size(); ++j) {
        const LocalLight& light = lit.lights[j];
        if (light.type == LocalLight::Type::None) {
            continue;
        }
        const float a = luminance(lit.arriving[j]);
        const float ramp = std::clamp((a - 0.5f * kShadowMinLight) / kShadowMinLight, 0.0f, 1.0f);
        const float target = std::clamp(a / total * kShadowShareGain, 0.0f, 1.0f) * ramp * ramp * (3.0f - 2.0f * ramp);
        // Its slot: the one casting from it already; else a free one, else
        // the faintest (a third light's shadow still fading out goes).
        std::size_t slot = kShadowLights;
        for (std::size_t k = 0; k < kShadowLights && slot == kShadowLights; ++k) {
            if (!claimed[k] && s.lights[k].light.type != LocalLight::Type::None && same_light(s.lights[k].light, light)) {
                slot = k;
            }
        }
        if (slot == kShadowLights) {
            for (std::size_t k = 0; k < kShadowLights; ++k) {
                if (!claimed[k] && (slot == kShadowLights || s.lights[k].weight + s.lights[k].self <
                                                                 s.lights[slot].weight + s.lights[slot].self)) {
                    slot = k;
                }
            }
            s.lights[slot].light = light;
            s.lights[slot].weight = 0.0f;
            s.lights[slot].self = 0.0f;
        }
        claimed[slot] = true;
        s.lights[slot].target = target;
        // On the body itself (OpenBL's; render/self_shadow.hpp): by the light's share alone.
        s.lights[slot].self_target = self_shadows_ ? self_strength(a / total) : 0.0f;
    }
    const float ease = dt < 0.0f ? 1.0f : 1.0f - std::exp(-dt / kShadowEase);
    bool casts = false;
    bool remake = !s.bind_group;
    const glm::vec3 c(centre[0], centre[1], centre[2]);
    for (ShadowLight& l : s.lights) {
        l.weight += (l.target - l.weight) * ease;
        if (l.target <= 0.0f && l.weight < 0.002f) {
            l.weight = 0.0f;
        }
        l.self += (l.self_target - l.self) * ease;
        if (l.self_target <= 0.0f && l.self < 0.002f) {
            l.self = 0.0f;
        }
        if (l.light.type == LocalLight::Type::None) {
            l.weight = 0.0f;
            l.self = 0.0f;
        }
        if (l.weight <= 0.0f && l.self <= 0.0f) {
            l.weight = 0.0f;
            continue;
        }
        casts = casts || l.weight > 0.0f;
        // From the light (a directional one from far along it), a
        // perspective view just holding the character's reach round its centre.
        glm::vec3 from;
        glm::vec4 at;
        if (l.light.type == LocalLight::Type::Directional) {
            const glm::vec3 d(l.light.direction[0], l.light.direction[1], l.light.direction[2]);
            from = c - d * kSunDistance;
            at = glm::vec4(-d, 0.0f);
        } else {
            from = glm::vec3(l.light.position[0], l.light.position[1], l.light.position[2]);
            at = glm::vec4(from, 1.0f);
        }
        glm::vec3 along = c - from;
        float distance = glm::length(along);
        along = distance > 1e-3f ? along / distance : glm::vec3(0.0f, 0.0f, -1.0f);
        if (distance < kShadowRadius + 8.0f) { // A light within its reach: seen from just outside it.
            distance = kShadowRadius + 8.0f;
            from = c - along * distance;
        }
        const glm::vec3 up = std::abs(along.z) < 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
        const glm::mat4 view = glm::lookAt(from, c, up);
        glm::mat4 projection = perspective(2.0f * std::asin(kShadowRadius / distance), 1.0f,
                                                distance - kShadowRadius, distance + kShadowRadius);
        projection[1][1] *= -1.0f; // As the other views (Vulkan clip space has +Y down).
        const glm::mat4 vp = projection * view;
        std::memcpy(l.view_projection.data(), glm::value_ptr(vp), sizeof(l.view_projection));
        for (int k = 0; k < 4; ++k) {
            l.rows[static_cast<std::size_t>(k)] = vp[k][0];     // Clip x.
            l.rows[4 + static_cast<std::size_t>(k)] = vp[k][1]; // Clip y.
            l.rows[8 + static_cast<std::size_t>(k)] = vp[k][3]; // Clip w: the depth from the light.
        }
        l.rows[12] = at.x;
        l.rows[13] = at.y;
        l.rows[14] = at.z;
        l.rows[15] = at.w;
        l.rows[16] = l.weight;
        l.rows[17] = 0.5f * projection[0][0];
        l.rows[18] = distance;
        l.rows[19] = std::max(kBlobHalfWidth, kBlobHalfHeight * std::sqrt(std::max(1.0f - along.z * along.z, 0.0f)));
        if (!l.depth && shadow_mode_ != ShadowMode::Simple) {
            l.depth = device_.create_render_target(kShadowSize, kShadowSize);
            remake = true;
        }
    }
    stats_.with_shadow += casts;
    // The bind group, again if a depth map was made.
    std::array<const rhi::Texture*, kShadowLights> textures{};
    for (std::size_t k = 0; k < kShadowLights; ++k) {
        textures[k] = s.lights[k].depth ? &s.lights[k].depth->texture() : materials_.white();
    }
    if (remake || textures != s.bound) {
        if (s.bind_group) {
            retired_shadows_.emplace_back(RetiredShadow{nullptr, std::move(s.bind_group)}, draws_);
        }
        for (OwnGroup& g : s.groups) { // The body's own, which hold the maps too.
            retired_shadows_.emplace_back(RetiredShadow{nullptr, std::move(g.group)}, draws_);
        }
        s.groups.clear();
        for (auto& g : s.glowing) {
            retired_shadows_.emplace_back(RetiredShadow{nullptr, std::move(g)}, draws_);
        }
        s.glowing.clear();
        const rhi::Texture* group[] = {textures[0], textures[1], textures[2], blob_texture(), materials_.white()};
        s.bind_group = device_.create_bind_group(*shadow_pipeline_, *shadow_sampler_, group);
        s.bound = textures;
    }
    if (s.receivers && s.glowing.size() != s.receivers->glowing.size()) {
        for (const ShadowReceivers::Glowing& g : s.receivers->glowing) {
            const rhi::Texture* group[] = {textures[0], textures[1], textures[2], blob_texture(), g.texture};
            s.glowing.push_back(device_.create_bind_group(*shadow_pipeline_, *shadow_sampler_, group));
        }
    }
    return !waits;
}

// OpenBL's conversation face (render/face_shadow.hpp): whose it is, how much
// of it shows, and its key light's view of the head.
void CharacterRenderer::update_face(float time) {
    Face& f = face_;
    const float dt = f.time < 0.0f ? -1.0f : std::max(time - f.time, 0.0f);
    f.time = time;
    const float ease = dt < 0.0f ? 1.0f : 1.0f - std::exp(-dt / kFaceEase);
    const auto retire = [&] {
        for (Face::Group& g : f.groups) {
            retired_shadows_.emplace_back(RetiredShadow{nullptr, std::move(g.group)}, draws_);
        }
        f.groups.clear();
    };
    // Another's, or nobody's: this one's goes first.
    const bool stays = f.wanted >= 0 && f.wanted == f.entity;
    f.weight += ((stays ? 1.0f : 0.0f) - f.weight) * ease;
    if (!stays && (f.weight < 0.01f || f.entity < 0)) {
        f.weight = 0.0f;
        f.shade = 0.0f;
        f.key = {};
        f.entity = f.wanted;
        f.model = nullptr;
        retire();
    }
    const Instance* inst = f.entity >= 0 ? instance_of(f.entity) : nullptr;
    if (!inst || !inst->posed || inst->hidden || !inst->model || !inst->in_view) {
        f.shade = 0.0f; // Seen again, its shadow comes in anew.
        return;
    }
    if (f.model != inst->model || f.groups.size() > 96) { // (A cube map for each place it has stood.)
        f.model = inst->model;
        retire();
    }
    // The key light: the same one for as long as it brings the most; another
    // takes its place once this one's shadow has gone.
    const FaceKey key = face_key(inst->lighting);
    const LocalLight* best = key.light >= 0 ? &inst->lighting.lights[static_cast<std::size_t>(key.light)] : nullptr;
    const bool same = best && f.key.type != LocalLight::Type::None && same_light(f.key, *best);
    f.shade += ((same ? key.shade : 0.0f) - f.shade) * ease;
    if (!same && f.shade < 0.01f) {
        f.shade = 0.0f;
        f.key = best ? *best : LocalLight{};
    }
    if (f.key.type == LocalLight::Type::None) {
        return;
    }
    // Round the head's middle, a little under the eyes.
    glm::vec3 centre(inst->transform[12], inst->transform[13], inst->transform[14] + 64.0f);
    if (const auto eyes = attachment_position(f.entity, "eyes")) {
        centre = glm::vec3((*eyes)[0], (*eyes)[1], (*eyes)[2] - kFaceHeadDrop);
    } else if (const auto head = bone_position(f.entity, "Bip01 Head")) {
        centre = glm::vec3((*head)[0], (*head)[1], (*head)[2] + 3.0f);
    }
    const FaceView view = face_view(f.key, centre);
    std::memcpy(f.view_projection.data(), glm::value_ptr(view.view_projection), sizeof(f.view_projection));
    if (!f.depth) {
        f.depth = device_.create_render_target(kFaceMapSize, kFaceMapSize);
        retire();
    }
}

const rhi::BindGroup* CharacterRenderer::own_group(const Instance* self, const Mesh& mesh, const rhi::Texture* cube,
                                                   int map) {
    if (map != 0 && !face_.depth) {
        return nullptr;
    }
    // One that shades itself keeps its own (they hold its shadow lights'
    // maps); the conversation face's alone are kept with the face.
    Shadow* const own = self ? self->shadow.get() : nullptr;
    std::vector<OwnGroup>& groups = own ? own->groups : face_.groups;
    if (own && (own->model != self->model || groups.size() > 96)) { // (A cube map for each place it has stood.)
        for (OwnGroup& g : groups) {
            retired_shadows_.emplace_back(RetiredShadow{nullptr, std::move(g.group)}, draws_);
        }
        groups.clear();
        own->model = self->model;
    }
    for (const OwnGroup& g : groups) {
        if (g.mesh == &mesh && g.cube == cube && g.map == map) {
            return g.group.get();
        }
    }
    std::array<const rhi::Texture*, kSelfMaps> maps{};
    if (own) {
        for (std::size_t k = 0; k < kSelfMaps; ++k) {
            maps[k] = own->lights[k].depth ? &own->lights[k].depth->texture() : nullptr;
        }
    }
    const RenderMaterial& mm = *mesh.material;
    const rhi::Texture* const depth = map != 0 ? &face_.depth->texture() : nullptr;
    const rhi::Texture* textures[] = {mm.base,
                                      map == 1 ? depth : mm.base2,
                                      cube,
                                      mm.envmap_mask ? mm.envmap_mask : materials_.white(),
                                      mm.bumpmap ? mm.bumpmap : materials_.white(),
                                      map == 2 ? depth : mm.detail ? mm.detail : materials_.white()};
    groups.push_back({&mesh, cube, map, material_group(textures, maps)});
    return groups.back().group.get();
}

void CharacterRenderer::draw_shadow_textures(rhi::CommandList& cmd, const CharacterDrawSettings& settings) {
    // The conversation face's map: whatever the shadows' option says.
    face_.drawn = false;
    if (settings.face && settings.pixel_light && face_.entity >= 0 && face_.depth &&
        face_.shade * face_.weight > 0.0f && face_.key.type != LocalLight::Type::None) {
        const Instance* inst = instance_of(face_.entity);
        if (inst && inst->posed && !inst->hidden && inst->in_view && inst->model && inst->alpha >= 1.0f &&
            !inst->burn_start) {
            CharacterDrawSettings head = settings;
            head.envmaps = false;
            head.bumpmaps = false;
            head.visibility = nullptr;
            const float nothing[4] = {1, 1, 1, 0}; // The farthest depth: nothing in the way.
            cmd.begin_render_target(*face_.depth, nothing);
            draw_instance(cmd, face_.view_projection, head, *inst, false, true);
            cmd.end_render_target();
            face_.drawn = true;
        }
    }
    if (!shadows_on()) {
        return;
    }
    CharacterDrawSettings silhouette = settings;
    silhouette.envmaps = false;
    silhouette.bumpmaps = false;
    silhouette.visibility = nullptr;
    const float clear[4] = {1, 1, 1, 0}; // The farthest depth: nothing in the way.
    for (std::size_t i = 0; i < instances_.size(); ++i) {
        Instance& inst = instances_[i];
        if (!inst.shadow) {
            continue;
        }
        Shadow& s = *inst.shadow;
        s.ready = false;
        for (ShadowLight& l : s.lights) {
            l.drawn = false;
            l.own = false;
        }
        // Updated this frame (seen), shown, with something to fall on.
        if (inst.hidden || !inst.in_view || !s.bind_group || !casts_shadow(i)) {
            continue;
        }
        s.ready = s.receivers &&
                  (!settings.visibility ||
                   settings.visibility->object(s.receivers->leaves, s.receivers->mins, s.receivers->maxs));
        // It shades itself (OpenBL's; render/self_shadow.hpp): its lights'
        // maps are drawn for the body's own sake too, where the view can
        // see it within the reach of that.
        const float ex = inst.transform[12] - settings.eye[0], ey = inst.transform[13] - settings.eye[1],
                    ez = inst.transform[14] + kCharacterCentre - settings.eye[2];
        const bool shades = settings.self_shadows && settings.pixel_light && !inst.shadow_only &&
                            inst.alpha >= 1.0f && !inst.burn_start &&
                            self_reach(std::sqrt(ex * ex + ey * ey + ez * ez), settings.self_zoom) > 0.0f &&
                            (!settings.visibility ||
                             settings.visibility->object(inst.leaves, inst.mins, inst.maxs));
        if ((!s.ready && !shades) || shadow_mode_ == ShadowMode::Simple) {
            continue; // Simple: the blob, without the depth.
        }
        for (ShadowLight& l : s.lights) {
            if (!l.depth || !((s.ready && l.weight > 0.0f) || (shades && l.self > 0.0f))) {
                continue;
            }
            cmd.begin_render_target(*l.depth, clear);
            draw_instance(cmd, l.view_projection, silhouette, inst, false, true);
            cmd.end_render_target();
            l.drawn = true;
            l.own = shades && l.self > 0.0f;
        }
    }
}

std::size_t CharacterRenderer::draw_flash_casters(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                                  const DynamicLight& flash, std::size_t face,
                                                  const CharacterDrawSettings& settings) {
    CharacterDrawSettings silhouette = settings;
    silhouette.envmaps = false;
    silhouette.bumpmaps = false;
    silhouette.visibility = nullptr;
    const Instance* const shooter = flash.shooter != -1 ? instance_of(flash.shooter) : nullptr;
    std::size_t drawn = 0;
    for (std::size_t i = 0; i < instances_.size(); ++i) {
        const Instance& inst = instances_[i];
        if (inst.hidden || inst.shadow_only || !inst.posed || !inst.model || inst.alpha < 1.0f || inst.burn_start ||
            !casts_shadow(i)) {
            continue;
        }
        const Instance* const whose = inst.owner ? &instances_[*inst.owner] : &inst;
        // (By the trunk alone: a body's box takes in arms held out any way,
        // and reached into the picture of a camera just before its chest.)
        const formats::Vec3 trunk[2] = {{inst.transform[12] - 6.0f, inst.transform[13] - 6.0f, inst.transform[14]},
                                        {inst.transform[12] + 6.0f, inst.transform[13] + 6.0f, inst.transform[14] + 72.0f}};
        if (whose == shooter &&
            (inst.owner || (settings.visibility && !settings.visibility->object(inst.leaves, trunk[0], trunk[1])))) {
            continue;
        }
        float d2 = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            const float d = std::max({inst.mins[k] - flash.origin[k], 0.0f, flash.origin[k] - inst.maxs[k]});
            d2 += d * d;
        }
        if (d2 > flash.radius * flash.radius || (d2 <= 0.0f && whose != shooter) ||
            !flash_sees(face, flash.origin, inst.mins, inst.maxs)) {
            continue;
        }
        draw_instance(cmd, view_projection, silhouette, inst, false, true);
        ++drawn;
    }
    return drawn;
}

void CharacterRenderer::draw_shadows(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                     const CharacterDrawSettings& settings) {
    if (!shadows_on()) {
        return;
    }
    const auto fog = settings.fog.rows();
    bool bound = false;
    std::vector<float> data;
    for (const Instance& inst : instances_) {
        if (!inst.shadow || !inst.shadow->ready) {
            continue;
        }
        const Shadow& s = *inst.shadow;
        const ShadowReceivers& r = *s.receivers;
        if (settings.visibility && !settings.visibility->object(r.leaves, r.mins, r.maxs)) {
            continue;
        }
        // shaders/shadow.hlsl's: the fog, the contact shadow, five rows per light.
        data.assign(12 + 20 * kShadowLights, 0.0f);
        std::copy(fog.begin(), fog.end(), data.begin());
        // The body's own shape, or the disc at its feet (Simple's too).
        const bool shaped = settings.body_shade && shadow_mode_ != ShadowMode::Simple && !inst.owner;
        if (!shaped || s.body.empty()) {
            std::copy(s.feet.begin(), s.feet.end(), data.begin() + 8);
        }
        const std::size_t capsules = shaped ? body_rows(s, data) : 0;
        bool any = data[11] > 0.0f || capsules > 0;
        for (std::size_t k = 0; k < kShadowLights; ++k) {
            const ShadowLight& l = s.lights[k];
            if (l.weight > 0.0f && (shadow_mode_ == ShadowMode::Simple || l.drawn)) {
                std::copy(l.rows.begin(), l.rows.end(), data.begin() + 12 + 20 * static_cast<std::ptrdiff_t>(k));
                any = true;
            }
        }
        if (!any) {
            continue;
        }
        if (!bound) {
            cmd.set_pipeline(*shadow_pipeline_);
            bound = true;
        }
        cmd.set_shader_data(data.data(), data.size() * sizeof(float));
        ShadowPushConstants pc{};
        std::memcpy(pc.mvp, view_projection.data(), sizeof(pc.mvp));
        // shadow.hlsl's mode: 0 soft, 1 hard, 2 the blob.
        pc.params[0] = shadow_mode_ == ShadowMode::Soft ? 0.0f : shadow_mode_ == ShadowMode::Complex ? 1.0f : 2.0f;
        pc.params[1] = static_cast<float>(kShadowSize);
        pc.params[3] = static_cast<float>(capsules);
        cmd.set_bind_group(*s.bind_group);
        cmd.set_vertex_buffer(*r.vertices);
        cmd.set_index_buffer(*r.indices);
        cmd.push_constants(&pc, sizeof(pc));
        if (r.index_count) {
            cmd.draw_indexed(r.index_count);
        }
        pc.params[2] = -1.0f;
        for (std::size_t g = 0; g < r.glowing.size() && g < s.glowing.size(); ++g) {
            cmd.set_bind_group(*s.glowing[g]);
            cmd.push_constants(&pc, sizeof(pc));
            cmd.draw_indexed(r.glowing[g].count, r.glowing[g].first);
        }
    }
}

void CharacterRenderer::build_geometry(Geometry& g, const AssetSource& assets, const std::string& path) {
    const std::shared_ptr<const formats::MdlFile>& mdl = g.mdl;
    if (!mdl) {
        return;
    }
    auto vtx_data = assets.read(path.substr(0, path.size() - 4) + ".dx80.vtx");
    if (!vtx_data) {
        return;
    }
    const auto vtx = formats::parse_vtx(*vtx_data);
    if (mdl->checksum != vtx.checksum || vtx.body_parts.size() != mdl->body_parts.size()) {
        throw formats::FormatError("mdl/vtx mismatch");
    }
    std::vector<Vertex>& vertices = g.vertices;
    std::vector<std::uint32_t>& indices = g.indices;
    std::vector<std::uint32_t>& decal_indices = g.decal_indices;
    using MeshRange = Geometry::MeshRange;
    std::vector<MeshRange>& ranges = g.ranges;
    std::vector<std::uint32_t>& lod_indices = g.lod_indices;
    std::vector<float>& lod_switch = g.lod_switch;
    std::vector<ModelFlex>& flexes = g.flexes;
    std::uint32_t& flex_slots = g.flex_slots;
    std::vector<ClothPiece>& cloth = g.cloth;
    std::uint32_t& cloth_particles = g.cloth_particles;
    std::vector<ClothCapsule>& capsules = g.capsules;
    std::vector<ClothSphere>& spheres = g.spheres;
    bool needs_normals = false;
    // Every model of each body part (docs/RENDERING.md#body-groups): an
    // instance draws the one its body value picks (Model::shows).
    for (std::size_t b = 0; b < mdl->body_parts.size(); ++b) {
        const auto& part = mdl->body_parts[b];
        for (std::size_t m = 0; m < part.models.size() && m < vtx.body_parts[b].models.size(); ++m) {
            if (vtx.body_parts[b].models[m].lods.empty()) {
                continue;
            }
            const auto& mo = part.models[m];
            const auto& lods = vtx.body_parts[b].models[m].lods;
            const auto& lod = lods[0];
            if (lod_switch.empty()) {
                for (const auto& l : lods) {
                    lod_switch.push_back(l.switch_point);
                }
            }
            const auto base = static_cast<std::uint32_t>(vertices.size());
            needs_normals =
                needs_normals || std::any_of(mo.vertices.begin(), mo.vertices.end(),
                                             [](const formats::MdlVertex& v) { return !v.has_normal; });
            for (const auto& v : mo.vertices) {
                Vertex out{};
                out.flex_slot = -1.0f;
                std::memcpy(out.position, v.position.data(), sizeof(out.position));
                std::memcpy(out.uv, v.uv.data(), sizeof(out.uv));
                std::memcpy(out.normal, v.normal.data(), sizeof(out.normal));
                if (mo.has_tangents) {
                    std::memcpy(out.tangent, v.tangent.data(), sizeof(out.tangent));
                }
                for (std::size_t k = 0; k < v.weights.size(); ++k) {
                    out.bones[k] = v.bones[k] < mdl->bones.size() ? v.bones[k] : 0;
                    out.weights[k] = v.weights[k];
                }
                vertices.push_back(out);
            }
            // Flexes: give every vertex a flex moves a slot, and keep its offsets by slot.
            for (const auto& mesh : mo.meshes) {
                for (const auto& f : mesh.flexes) {
                    ModelFlex flex{f.flex, f.targets, {}};
                    for (const auto& fv : f.vertices) {
                        const std::size_t global = base + mesh.vertex_offset + fv.index;
                        if (global >= vertices.size()) {
                            continue;
                        }
                        if (vertices[global].flex_slot < 0) {
                            vertices[global].flex_slot = static_cast<float>(flex_slots++);
                        }
                        flex.deltas.push_back({static_cast<std::uint32_t>(vertices[global].flex_slot),
                                               fv.delta, fv.normal_delta});
                    }
                    flexes.push_back(std::move(flex));
                }
            }
            // Cloth: LOD 0 of piece p is table slot p. Each cloth vertex
            // follows one particle, and takes its normal turned round where
            // the particle index's bit 15 says so (StudioRender.dll 0x2c02385d).
            std::vector<std::size_t> piece_index(static_cast<std::size_t>(std::max(mo.cloth_pieces, 0)),
                                                 SIZE_MAX);
            for (const auto& c : mo.cloth) {
                if (c.slot >= piece_index.size()) {
                    continue;
                }
                ClothPiece piece;
                piece.cloth = &c;
                piece.first_slot = cloth_particles;
                for (const auto p : c.particles) {
                    piece.particles.push_back(mo.vertices[p]);
                }
                cloth_particles += static_cast<std::uint32_t>(c.particles.size());
                piece_index[c.slot] = cloth.size();
                cloth.push_back(std::move(piece));
            }
            for (const auto& mesh : mo.meshes) {
                for (std::size_t v = 0; v < mesh.cloth_piece.size(); ++v) {
                    const std::uint8_t p = mesh.cloth_piece[v];
                    const std::size_t global = base + mesh.vertex_offset + v;
                    if (p >= piece_index.size() || piece_index[p] == SIZE_MAX || global >= vertices.size()) {
                        continue;
                    }
                    const ClothPiece& piece = cloth[piece_index[p]];
                    const std::uint32_t particle = mesh.cloth_particle[v] & 0x7fffu;
                    if (particle >= piece.particles.size()) {
                        continue;
                    }
                    const float slot = static_cast<float>(piece.first_slot + particle) + 1.0f;
                    vertices[global].cloth = (mesh.cloth_particle[v] & 0x8000u) != 0 ? -slot : slot;
                }
            }
            for (const auto& c : mo.cloth_capsules) {
                capsules.push_back({c.bone, {c.start, c.end, c.radius}});
            }
            for (const auto& s : mo.cloth_spheres) {
                spheres.push_back({s.bone, {s.centre, s.radius}});
            }
            for (std::size_t me = 0; me < mo.meshes.size() && me < lod.meshes.size(); ++me) {
                const auto tris = lod.meshes[me].triangles();
                if (tris.empty()) {
                    continue;
                }
                // An eye's mesh (material type 1) names its eyeball.
                const formats::MdlMesh& mm = mo.meshes[me];
                const bool eye = mm.material_type == 1 && mm.material_param >= 0 &&
                                 static_cast<std::size_t>(mm.material_param) < mo.eyeballs.size();
                MeshRange r{static_cast<std::uint32_t>(indices.size()),
                            static_cast<std::uint32_t>(tris.size()),
                            mm.material,
                            eye ? &mo.eyeballs[static_cast<std::size_t>(mm.material_param)] : nullptr,
                            {},
                            static_cast<std::int32_t>(b),
                            static_cast<std::int32_t>(m)};
                // The same mesh's other levels of detail (the same vertices).
                for (std::size_t l = 1; l < lods.size(); ++l) {
                    const auto more = me < lods[l].meshes.size() ? lods[l].meshes[me].triangles()
                                                                 : std::vector<std::uint32_t>{};
                    r.lods.push_back({static_cast<std::uint32_t>(lod_indices.size()),
                                      static_cast<std::uint32_t>(more.size())});
                    for (std::uint32_t t : more) {
                        lod_indices.push_back(base + mo.meshes[me].vertex_offset + t);
                    }
                }
                ranges.push_back(std::move(r));
                for (std::uint32_t t : tris) {
                    indices.push_back(base + mo.meshes[me].vertex_offset + t);
                    if (!eye) {
                        decal_indices.push_back(base + mo.meshes[me].vertex_offset + t);
                    }
                }
                if (!eye) {
                    g.decal_parts.insert(g.decal_parts.end(), tris.size() / 3,
                                         {static_cast<std::int32_t>(b), static_cast<std::int32_t>(m)});
                }
            }
        }
    }
    if (!indices.empty() && needs_normals) {
        std::vector<std::array<float, 3>> positions;
        for (const Vertex& v : vertices) {
            positions.push_back({v.position[0], v.position[1], v.position[2]});
        }
        const auto normals = detail::smooth_normals(positions, indices);
        for (std::size_t v = 0; v < vertices.size(); ++v) {
            std::memcpy(vertices[v].normal, normals[v].data(), sizeof(vertices[v].normal));
        }
    }
}

void CharacterRenderer::prepare_models(const std::vector<std::string>& paths) {
    // Each model's file from the library, in order; then their vertices on every thread.
    std::vector<std::string> todo;
    std::vector<std::unique_ptr<Geometry>> built;
    std::unordered_set<std::string> seen;
    for (const std::string& path : paths) {
        if (!models_.contains(path) && !prepared_.contains(path) && seen.insert(path).second) {
            built.push_back(std::make_unique<Geometry>());
            built.back()->mdl = library_.load(path);
            todo.push_back(path);
        }
    }
    core::JobPool::shared().parallel_for(built.size(), [&](std::size_t i) {
        try {
            build_geometry(*built[i], assets_, todo[i]);
        } catch (...) {
            built[i]->error = std::current_exception();
        }
    });
    for (std::size_t i = 0; i < todo.size(); ++i) {
        prepared_.emplace(std::move(todo[i]), std::move(built[i]));
    }
}

const CharacterRenderer::Model* CharacterRenderer::load_model(const std::string& path) {
    if (auto it = models_.find(path); it != models_.end()) {
        return it->second.get();
    }
    std::unique_ptr<Model> model;
    try {
        std::unique_ptr<Geometry> g;
        if (auto it = prepared_.find(path); it != prepared_.end()) {
            g = std::move(it->second);
            prepared_.erase(it);
        } else {
            g = std::make_unique<Geometry>();
            g->mdl = library_.load(path);
            try {
                build_geometry(*g, assets_, path);
            } catch (...) {
                g->error = std::current_exception();
            }
        }
        if (g->error) {
            std::rethrow_exception(g->error);
        }
        if (!g->indices.empty()) {
            const std::shared_ptr<const formats::MdlFile>& mdl = g->mdl;
            const std::vector<Vertex>& vertices = g->vertices;
            std::vector<std::uint32_t>& indices = g->indices;
            std::vector<std::uint32_t>& decal_indices = g->decal_indices;
            using MeshRange = Geometry::MeshRange;
            const std::vector<MeshRange>& ranges = g->ranges;
            const std::vector<std::uint32_t>& lod_indices = g->lod_indices;
            std::vector<float>& lod_switch = g->lod_switch;
            std::vector<ModelFlex>& flexes = g->flexes;
            const std::uint32_t flex_slots = g->flex_slots;
            std::vector<ClothPiece>& cloth = g->cloth;
            const std::uint32_t cloth_particles = g->cloth_particles;
            std::vector<ClothCapsule>& capsules = g->capsules;
            std::vector<ClothSphere>& spheres = g->spheres;
            model = std::make_unique<Model>();
            model->mdl = mdl;
            model->flexes = std::move(flexes);
            model->flex_slots = flex_slots;
            model->cloth = std::move(cloth);
            model->cloth_particles = cloth_particles;
            model->cloth_capsules = std::move(capsules);
            model->cloth_spheres = std::move(spheres);
            // The other levels of detail's triangles after LOD 0's.
            const auto lod_base = static_cast<std::uint32_t>(indices.size());
            indices.insert(indices.end(), lod_indices.begin(), lod_indices.end());
            model->lod_switch = std::move(lod_switch);
            model->vertices = device_.create_buffer({vertices.size() * sizeof(Vertex), rhi::BufferUsage::Vertex},
                                                    std::as_bytes(std::span(vertices)));
            model->indices = device_.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                                   std::as_bytes(std::span(indices)));
            model->cpu_vertices.resize(vertices.size() * sizeof(Vertex));
            std::memcpy(model->cpu_vertices.data(), vertices.data(), model->cpu_vertices.size());
            model->decal_indices = std::move(decal_indices);
            model->decal_parts = std::move(g->decal_parts);
            for (const formats::MdlBodyPart& part : mdl->body_parts) {
                model->parts.push_back({part.base, static_cast<std::int32_t>(part.models.size())});
            }
            const std::size_t families = std::max<std::size_t>(1, mdl->skin_families.size());
            model->skins.resize(families);
            for (std::size_t f = 0; f < families; ++f) {
                for (const MeshRange& r : ranges) {
                    Mesh mesh;
                    mesh.first_index = r.first;
                    mesh.index_count = r.count;
                    for (const auto& [first, count] : r.lods) {
                        mesh.lods.push_back({lod_base + first, count});
                    }
                    mesh.eyeball = r.eyeball;
                    mesh.part = r.part;
                    mesh.choice = r.choice;
                    mesh.material =
                        &materials_.material(detail::model_material_name(assets_, *mdl, mdl->texture_for(r.material, f)));
                    if (mesh.material->skip) {
                        continue;
                    }
                    const RenderMaterial& mm = *mesh.material;
                    const rhi::Texture* envmap = mm.envmap ? mm.envmap : materials_.black_cube();
                    const rhi::Texture* mask = mm.envmap_mask ? mm.envmap_mask : materials_.white();
                    const rhi::Texture* bump = mm.bumpmap           ? mm.bumpmap
                                               : mm.shipped_bumpmap ? mm.shipped_bumpmap
                                                                    : materials_.white();
                    const rhi::Texture* detail_map = mm.detail ? mm.detail : materials_.white();
                    const rhi::Texture* textures[] = {mm.base, mm.base2, envmap, mask, bump, detail_map};
                    mesh.bind_group = material_group(textures);
                    for (const rhi::Texture* frame : mm.base_frames) {
                        const rhi::Texture* frame_textures[] = {frame, mm.eyes ? mm.base2 : frame, envmap, mask, bump,
                                                                detail_map};
                        mesh.frame_bind_groups.push_back(
                            material_group(frame_textures));
                    }
                    model->skins[f].push_back(std::move(mesh));
                }
            }
            ++stats_.models;
        }
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "character %s: %s\n", path.c_str(), e.what());
        model.reset();
    }
    if (!model) {
        ++stats_.missing_models;
    }
    return models_.emplace(path, std::move(model)).first->second.get();
}

void CharacterRenderer::set_entity_states(const std::vector<EntityState>& states) {
    // NPCs are lit again where they are as they move or turn, as the
    // player's body is (Source lights a model from where it stands; the
    // original's own code for it is not read): until 2026-12-07 an NPC kept the light of the
    // place it spawned, so a pedestrian walking from a lamp into the dark,
    // or a body falling into the light, was lit as where it began. A few a
    // frame (sampling traces rays), every 16 units or 10 degrees; the rest
    // wait their turn.
    int relights = 0;
    for (Instance& inst : instances_) {
        if (inst.entity < 0 || static_cast<std::size_t>(inst.entity) >= states.size()) {
            continue;
        }
        apply_state(inst, states[static_cast<std::size_t>(inst.entity)], relights);
    }
}

void CharacterRenderer::set_entity_state(std::int32_t entity, const EntityState& state) {
    int relights = 0;
    for (Instance& inst : instances_) {
        if (inst.entity == entity) {
            apply_state(inst, state, relights);
        }
    }
}

void CharacterRenderer::apply_state(Instance& inst, const EntityState& state, int& relights) {
    constexpr int kRelightsPerFrame = 8;
    inst.hidden = state.hidden;
    inst.body = state.body;
    // Its skin, as it is told (FadeToSkin, Skin): the warrens' Gary stands in
    // his model's transparent one until he says "Boo!".
    if (!inst.owner && inst.model && state.skin >= 0 && static_cast<std::size_t>(state.skin) < inst.model->skins.size() &&
        static_cast<std::size_t>(state.skin) != inst.skin) {
        inst.skin = static_cast<std::size_t>(state.skin);
        inst.envmapped = inst.has_translucent = false;
        for (const Mesh& mesh : inst.model->skins[inst.skin]) {
            inst.envmapped = inst.envmapped || mesh.material->envmap;
            inst.has_translucent = inst.has_translucent || mesh.material->translucent;
        }
        if (inst.envmapped) {
            inst.cubemap = materials_.nearest_cubemap(
                {inst.transform[12], inst.transform[13], inst.transform[14] + kLightingHeight});
        }
    }
    inst.frozen = state.frozen;
    inst.kindred = state.kindred;
    inst.unblinking = state.unblinking;
    inst.tint = state.color;
    // A body fading out (Npc::corpse_fade) is drawn at its alpha; the
    // bosses' change sets its own (set_shape_change).
    if (state.alpha < 1.0f || inst.faded) {
        inst.alpha = state.alpha;
        inst.faded = state.alpha < 1.0f;
    }
    // Turned (an NPC facing whoever talks to it): the motion after the
    // map pose. Its lighting stays as sampled in the map pose.
    const std::array<float, 3> before{inst.transform[12], inst.transform[13], inst.transform[14]};
    inst.transform = state.transform ? multiply(transform_matrix(*state.transform), inst.map_transform)
                                     : inst.map_transform;
    // Moved further in a frame than anything goes: put there (Source's
    // EF_NOINTERP, which CineCleanup sets, 0x1027d6c6). A fade from the pose
    // it left would draw that pose from the new place.
    if (std::hypot(inst.transform[12] - before[0], inst.transform[13] - before[1], inst.transform[14] - before[2]) > 64.0f) {
        inst.cut = true;
    }
    if (state.transform && !inst.owner && !inst.cinematic && relights < kRelightsPerFrame) {
        const formats::Vec3 at{inst.transform[12], inst.transform[13], inst.transform[14]};
        const float yaw = glm::degrees(std::atan2(inst.transform[1], inst.transform[0]));
        const float dx = at[0] - inst.lit_at[0], dy = at[1] - inst.lit_at[1], dz = at[2] - inst.lit_at[2];
        // (A reading along the world's axes holds through a turn.)
        const bool turned = !inst.lit_world && std::abs(std::remainder(yaw - inst.lit_yaw, 360.0f)) > 10.0f;
        if (dx * dx + dy * dy + dz * dz > 256.0f || turned || inst.lit_world != eased_lighting_) {
            light_instance(inst, at, yaw);
            inst.lit_at = at;
            inst.lit_yaw = yaw;
            if (inst.envmapped) {
                inst.cubemap = materials_.nearest_cubemap({at[0], at[1], at[2] + kLightingHeight});
            }
            ++relights;
        }
    }
    inst.wanted = state.sequence;
    inst.extra_models = state.extra_models;
    inst.rename_from = state.rename_from;
    inst.rename_to = state.rename_to;
    inst.wanted_number = state.sequence_number;
    inst.wanted_cycle = state.sequence_cycle;
    inst.wanted_rate = state.sequence_rate;
    inst.wanted_paused = state.sequence_paused;
    inst.hold = state.sequence_hold;
    if (inst.player && !inst.path.empty() && state.move_yaw != inst.move_yaw) {
        inst.move_yaw = state.move_yaw;
        inst.player->set_pose_parameter("move_yaw", inst.move_yaw);
    }
    for (const auto& [name, value] : state.poses) {
        const auto pose = std::find_if(inst.poses.begin(), inst.poses.end(),
                                       [&](const auto& p) { return p.first == name; });
        if (pose != inst.poses.end() && pose->second == value) {
            continue;
        }
        if (pose != inst.poses.end()) {
            pose->second = value;
        } else {
            inst.poses.emplace_back(name, value);
        }
        if (inst.player && !inst.path.empty()) {
            inst.player->set_pose_parameter(name, value);
        }
    }
    // (One no longer given, its actions over, is at rest again: a gunman's
    // aim with his fight.)
    std::erase_if(inst.poses, [&](const auto& kept) {
        if (std::any_of(state.poses.begin(), state.poses.end(), [&](const auto& p) { return p.first == kept.first; })) {
            return false;
        }
        if (inst.player && !inst.path.empty()) {
            inst.player->set_pose_parameter(kept.first, 0.0f);
        }
        return true;
    });
    // The simulation's flex controllers: applied with the next blink
    // check (update_blink).
    if (state.flexes != inst.flexes) {
        inst.flexes = state.flexes;
        inst.flex_dirty = true;
    }
    inst.layers = state.layers;
    inst.flinches = state.flinches;
    // Moved away (knocked back): the leaves and box it stands in again.
    const formats::Vec3 at{inst.transform[12], inst.transform[13], inst.transform[14]};
    const float dx = at[0] - inst.placed[0], dy = at[1] - inst.placed[1], dz = at[2] - inst.placed[2];
    if (dx * dx + dy * dy + dz * dz > 64.0f) {
        inst.placed = at;
        inst.leaves = formats::leaves_in_box(bsp_, {at[0] - 16, at[1] - 16, at[2]}, {at[0] + 16, at[1] + 16, at[2] + 72});
        inst.mins = {at[0] - 48, at[1] - 48, at[2] - 16};
        inst.maxs = {at[0] + 48, at[1] + 48, at[2] + 96};
    }
}

const rhi::Pipeline* CharacterRenderer::lod_pipeline(const rhi::Pipeline& plain) const {
    if (&plain == overlay_modulate_.get()) {
        return lod_overlay_modulate_.get();
    }
    for (std::size_t b = 0; b < pipelines_.size(); ++b) {
        for (std::size_t c = 0; c < pipelines_[b].size(); ++c) {
            if (&plain == pipelines_[b][c].get()) {
                return lod_pipelines_[b][c].get();
            }
        }
    }
    return nullptr;
}

void CharacterRenderer::update_lods(const LodView& view) {
    for (Instance& inst : instances_) {
        const LodBlend blend = inst.model ? studio_lod_blend(view, inst.model->lod_switch, inst.mins, inst.maxs)
                                          : LodBlend{};
        inst.lod = static_cast<std::uint8_t>(blend.lod);
        inst.lod_next = blend.next;
    }
}

namespace {

// The local lights a character shows: those of some weight (EasedLighting's).
std::array<LocalLight, kEasedLights> shown_lights(const EasedLighting& eased) {
    std::array<LocalLight, kEasedLights> shown;
    for (std::size_t l = 0; l < kEasedLights; ++l) {
        if (eased.lights[l].weight > 0.0f) {
            shown[l] = eased.lights[l].light;
        }
    }
    return shown;
}

} // namespace

std::size_t CharacterRenderer::lit_by_lamps(const LampRows& lamps) const {
    std::size_t count = 0;
    for (const Instance& inst : instances_) {
        const std::array<int, kLampMaps> of = lamps_lights(lamps, shown_lights(inst.shown));
        count += std::any_of(of.begin(), of.end(), [](int light) { return light >= 0; }) ||
                 std::any_of(inst.shown.in_cube.begin(), inst.shown.in_cube.end(),
                             [&](const CubeLamp& l) { return l.used() && lamp_at(lamps, l.position) >= 0; });
    }
    return count;
}

std::vector<ActorBox> CharacterRenderer::scene_actors() const {
    std::vector<ActorBox> out;
    for (const Instance& inst : instances_) {
        if (inst.cinematic && !inst.hidden) {
            out.push_back({inst.mins, inst.maxs});
        }
    }
    return out;
}

CharacterRenderer::SelfShaded CharacterRenderer::self_shaded() const {
    SelfShaded out;
    for (const Instance& inst : instances_) {
        if (!inst.shadow || inst.hidden || inst.shadow_only) {
            continue;
        }
        std::size_t lights = 0;
        for (const ShadowLight& l : inst.shadow->lights) {
            if (!l.own || !l.depth) {
                continue;
            }
            for (const EasedLighting::Light& shown : inst.shown.lights) {
                if (shown.light.type != LocalLight::Type::None && shown.weight > 0.0f &&
                    same_light(shown.light, l.light)) {
                    ++lights;
                    out.most = std::max(out.most, l.self);
                    break;
                }
            }
        }
        out.characters += lights > 0;
        out.lights += lights;
    }
    return out;
}

void CharacterRenderer::update_lighting(const std::array<float, LightStyles::kCount>& styles) {
    for (Instance& inst : instances_) {
        if (inst.styled && inst.styled->update(styles, inst.lighting)) {
            show_lighting(inst); // A flicker is not eased.
        }
    }
}

void CharacterRenderer::update(float time, const formats::ViewVisibility* visible,
                               std::span<const formats::ViewVisibility* const> monitors) {
    ++frame_;
    // What each is drawn lit by: with OpenBL's Model Lighting eased to its
    // latest reading, else the reading itself. (What one holds takes its
    // holder's, below.)
    const float share =
        light_ease_share(eased_time_ < 0.0f ? 0.0f : std::clamp(time - eased_time_, 0.0f, 0.1f));
    eased_time_ = time;
    for (Instance& inst : instances_) {
        if (inst.owner) {
            continue;
        }
        if (!eased_lighting_ || inst.shown_world != inst.lit_world) {
            show_lighting(inst);
        } else {
            inst.shown.ease(inst.lighting, share);
        }
    }
    constexpr int kPosedRelightsPerFrame = 4;
    int posed_relights = 0;
    // A ragdoll's bones are the world's (set_ragdoll), once it has them all.
    const auto ragdolled = [](const Instance& inst) {
        return !inst.ragdoll.empty() && inst.model && inst.model->mdl &&
               inst.ragdoll.size() == inst.model->mdl->bones.size();
    };
    // First, in order: which are seen, their shadows (made on this thread,
    // which has the device) and what each plays; and who is to be posed.
    std::vector<std::size_t>& posing = posing_;
    posing.clear();
    for (Instance& inst : instances_) {
        if (inst.released) {
            inst.in_view = false;
            continue;
        }
        if (inst.burn_start) {
            inst.burn_fade = burn_fade(time - *inst.burn_start);
        }
        // A choreographed scene's actor is always posed: its sequence may
        // carry it into sight from where it was last seen. What one holds is
        // seen as its holder is (the holder comes first): it takes its
        // holder's leaves only when updated below, so judged by its own it
        // stayed culled where the holder had been (sp_ninesintro's bat, on
        // sabbat2 from where he waits out of sight).
        inst.in_view = inst.owner ? instances_[*inst.owner].in_view
                                  : !visible || visible->any_leaf(inst.leaves) || !inst.extra_models.empty() ||
                                        std::any_of(monitors.begin(), monitors.end(), [&](const auto* m) {
                                            return m && m->any_leaf(inst.leaves);
                                        });
        if (!inst.in_view) {
            continue;
        }
        if (inst.player && inst.frozen) {
            // Stopped where it is: nothing new is played.
            if (!inst.held) {
                inst.player->set_rate(time, 0.0f);
                inst.held = true;
            }
        } else if (inst.player && !inst.path.empty() && (inst.wanted_number != inst.played_number || inst.replay)) {
            // The simulation's sequence (or, asked for none or for ACT_IDLE,
            // an idle picked by weight).
            inst.played_number = inst.wanted_number;
            inst.replay = false;
            inst.held = false;
            inst.paused = false;
            std::optional<ModelLibrary::SequenceRef> found;
            inst.idling = inst.wanted.empty() || formats::iequals(inst.wanted, "ACT_IDLE");
            inst.cinematic = false;
            if (inst.idling) {
                found = pick_idle(inst);
            } else {
                const auto accept = [&](const formats::MdlSequence& s) {
                    return formats::iequals(s.label, inst.wanted) || formats::iequals(s.activity_name, inst.wanted);
                };
                found = library_.find_sequence(inst.path, accept);
                // Else a choreographed scene's extra models, in order
                // (LookupSequence, 0x1008f7b0), its skeleton renamed there.
                for (std::size_t m = 0; !found && m < inst.extra_models.size(); ++m) {
                    found = library_.find_sequence(inst.extra_models[m], accept);
                    if (found) {
                        inst.player->rename_bones(found->file.get(), inst.rename_from, inst.rename_to);
                        inst.cinematic = true;
                    }
                }
            }
            if (found) {
                if (inst.cut) {
                    inst.player->cut();
                }
                inst.player->play(found->file, found->sequence, time, inst.idling ? 0.0f : inst.wanted_cycle);
                if (inst.wanted_rate != 1.0f) {
                    inst.player->set_rate(time, inst.wanted_rate);
                }
            }
            inst.idle_cycle = 0.0f;
        } else if (inst.player && inst.idling && !inst.hold) {
            // An idle finished (a fidget's end, or a loop come round): the
            // next is picked by weight again, so idle01 mostly loops on and a
            // fidget plays now and then. Source's NPCs pick their activity's
            // sequence afresh as the last one finishes (OpenBL's reading).
            const float c = inst.player->cycle(time);
            const auto current = inst.player->current();
            const bool finished = current && (current->looping ? c + 0.5f < inst.idle_cycle : c >= 1.0f);
            inst.idle_cycle = c;
            if (finished) {
                if (const auto next = pick_idle(inst)) {
                    const bool same = next->file.get() == current->file && next->sequence == current->sequence;
                    if (!same || !current->looping) {
                        inst.player->play(next->file, next->sequence, time);
                        if (inst.wanted_rate != 1.0f) {
                            inst.player->set_rate(time, inst.wanted_rate);
                        }
                        inst.idle_cycle = 0.0f;
                    }
                }
            }
        }
        inst.cut = false;
        if (inst.player && !inst.held && inst.wanted_paused != inst.paused) {
            inst.paused = inst.wanted_paused;
            inst.player->set_rate(time, inst.paused ? 0.0f : inst.wanted_rate);
        }
        if (inst.player && inst.hold && !inst.held && inst.player->cycle(time) >= *inst.hold) {
            inst.player->set_rate(time, 0.0f);
            inst.held = true;
        }
        // The gestures its code added (EntityState::layers), each once, as
        // far along as it is; one no longer listed is forgotten (its
        // gesture plays on to its end, as an autokilled layer does).
        if (inst.player && !inst.path.empty()) {
            std::erase_if(inst.layers_added, [&](const auto& added) {
                return std::none_of(inst.layers.begin(), inst.layers.end(), [&](const EntityState::Layer& l) {
                    return l.sequence == added.first && l.key == added.second;
                });
            });
            for (const EntityState::Layer& l : inst.layers) {
                const std::pair<std::string, double> id{l.sequence, l.key};
                if (std::find(inst.layers_added.begin(), inst.layers_added.end(), id) != inst.layers_added.end()) {
                    continue;
                }
                inst.layers_added.push_back(id);
                const auto found = library_.find_sequence(inst.path, [&](const formats::MdlSequence& s) {
                    return formats::iequals(s.activity_name, l.sequence) || formats::iequals(s.label, l.sequence);
                });
                if (found) {
                    inst.player->add_gesture(found->file, found->sequence, time - l.age, l.seconds);
                }
            }
        }
        // The jerks of the hits it has just taken, each once, where its
        // model has the pose.
        if (inst.player && !inst.path.empty()) {
            std::uint32_t newest = inst.flinched;
            for (const EntityState::Flinch& f : inst.flinches) {
                if (f.serial <= inst.flinched) {
                    continue;
                }
                newest = std::max(newest, f.serial);
                const std::string_view activity = f.head ? "ACT_HIT_HEAD" : "ACT_HIT_TORSO";
                const auto found = library_.find_sequence(
                    inst.path, [&](const formats::MdlSequence& s) { return formats::iequals(s.activity_name, activity); });
                if (found) {
                    inst.player->flinch(found->file, found->sequence, time - f.age, f.yaw);
                }
            }
            inst.flinched = newest;
        }
        if (!inst.owner && (ragdolled(inst) || inst.player)) {
            posing.push_back(static_cast<std::size_t>(&inst - instances_.data()));
        }
    }
    // Then the poses, each character its own, on the workers.
    pose_errors_.assign(posing.size(), {});
    core::JobPool::shared().parallel_for(posing.size(), [&](std::size_t k) {
        Instance& inst = instances_[posing[k]];
        if (ragdolled(inst)) {
            // A ragdoll: its bones, from the world into the model.
            const formats::MdlMatrix to_model = invert(rows_of(inst.transform));
            std::vector<formats::MdlMatrix> world(inst.ragdoll.size());
            for (std::size_t b = 0; b < world.size(); ++b) {
                world[b] = concat(to_model, inst.ragdoll[b]);
            }
            inst.skinning = formats::mdl_skinning_matrices(inst.model->mdl->bones, world);
            inst.posed = true;
            return;
        }
        const auto& bones = inst.model->mdl->bones;
        try {
            std::vector<formats::MdlMatrix> world = formats::mdl_world_transforms(bones, inst.player->pose(time));
            pose_chains(inst, world, time);
            if (inst.throb_start) {
                // Blood Boil: each bone swelling on its own beat.
                if (!inst.throb || inst.throb->bulge.size() != bones.size()) {
                    inst.throb = anim::make_throb(bones, static_cast<std::uint32_t>(inst.entity) * 7919u + 1u);
                }
                anim::apply_throb(*inst.throb, time - *inst.throb_start, world);
            }
            inst.skinning = formats::mdl_skinning_matrices(bones, world);
            inst.posed = true;
        } catch (const formats::FormatError& e) {
            pose_errors_[k] = e.what();
        }
    });
    // Then, in order again, what each pose leads to: the weapons in their
    // holders' hands (a holder comes before what it holds), the changes of
    // shape (a double after its original), events, lighting, faces, cloth.
    std::size_t next_posed = 0;
    for (Instance& inst : instances_) {
        if (!inst.in_view) {
            // What one holds goes with its holder, seen or not: a boss sent
            // out of the room, or hidden, between two frames left its sword
            // behind, drawn where it had last been (the Lasombra of Prelude
            // II's Empire hotel).
            if (inst.owner) {
                const Instance& owner = instances_[*inst.owner];
                inst.leaves = owner.leaves;
                inst.hidden = inst.hidden || owner.hidden;
            }
            continue;
        }
        const std::size_t index = static_cast<std::size_t>(&inst - instances_.data());
        const std::string* pose_error = nullptr;
        if (next_posed < posing.size() && posing[next_posed] == index) {
            pose_error = pose_errors_[next_posed].empty() ? nullptr : &pose_errors_[next_posed];
            ++next_posed;
        }
        if (inst.owner) {
            // A weapon: where its owner's hands are.
            const Instance& owner = instances_[*inst.owner];
            inst.transform = owner.transform;
            inst.hidden = owner.hidden;
            inst.shadow_only = owner.shadow_only;
            inst.alpha = owner.alpha; // Seen through as its holder is.
            inst.lighting = owner.lighting;
            inst.shown = owner.shown;
            inst.lit_world = owner.lit_world;
            inst.shown_world = owner.shown_world;
            inst.leaves = owner.leaves;
            inst.mins = owner.mins;
            inst.maxs = owner.maxs;
            const auto& bones = inst.model->mdl->bones;
            const auto& theirs = owner.model->mdl->bones;
            std::vector<formats::MdlMatrix> world(bones.size());
            // The view model's hands playing their own copy of its sequence:
            // the bones it lacks as that copy poses them.
            std::vector<formats::MdlMatrix> own;
            if (inst.player && inst.player->playing()) {
                own = formats::mdl_world_transforms(bones, inst.player->pose(time));
                // Set where the view model is by their shared root bone (the
                // hands lack the view model's origin offset: the weapon
                // script's origin_z 68, "should match the viewmodel QC").
                for (std::size_t b = 0; b < bones.size(); ++b) {
                    const std::int32_t o = inst.owner_bone[b];
                    if (bones[b].parent < 0 && o >= 0 && static_cast<std::size_t>(o) < owner.skinning.size()) {
                        const formats::MdlMatrix theirs_world = concat(
                            owner.skinning[static_cast<std::size_t>(o)], invert(theirs[static_cast<std::size_t>(o)].pose_to_bone));
                        const formats::MdlMatrix align = concat(theirs_world, invert(own[b]));
                        for (formats::MdlMatrix& m : own) {
                            m = concat(align, m);
                        }
                        break;
                    }
                }
            }
            for (std::size_t b = 0; b < bones.size(); ++b) {
                const std::int32_t o = inst.owner_bone[b];
                const std::int32_t parent = bones[b].parent;
                if (o >= 0 && static_cast<std::size_t>(o) < owner.skinning.size()) {
                    world[b] = concat(owner.skinning[static_cast<std::size_t>(o)],
                                      invert(theirs[static_cast<std::size_t>(o)].pose_to_bone));
                } else if (b < own.size()) {
                    world[b] = own[b];
                } else if (parent >= 0) {
                    world[b] = concat(world[static_cast<std::size_t>(parent)], inst.carried[b]);
                } else {
                    world[b] = inst.carried[b];
                }
            }
            inst.skinning = formats::mdl_skinning_matrices(bones, world);
            inst.posed = owner.posed;
            inst.hidden = owner.hidden || !owner.posed;
            continue;
        }
        if (ragdolled(inst)) {
            // (Posed above.)
        } else if (inst.player) {
            if (pose_error) {
                std::fprintf(stderr, "animation: %s\n", pose_error->c_str());
                inst.player.reset();
            }
            if (inst.player) {
                const bool body = player_ && index == player_->instance;
                const bool view = view_ && index == view_->instance;
                // The double of the body's change of shape (it comes after
                // the body, so both are posed by now): the two skeletons
                // changed one into the other.
                const auto morph = [](Instance& a, Instance& b, float t) {
                    if (!a.posed || !b.posed || !a.model || !b.model ||
                        a.skinning.size() != a.model->mdl->bones.size() ||
                        b.skinning.size() != b.model->mdl->bones.size()) {
                        return;
                    }
                    const auto& theirs = a.model->mdl->bones;
                    const auto& ours = b.model->mdl->bones;
                    std::vector<formats::MdlMatrix> from(theirs.size()), to(ours.size());
                    for (std::size_t n = 0; n < theirs.size(); ++n) {
                        from[n] = concat(a.skinning[n], invert(theirs[n].pose_to_bone));
                    }
                    for (std::size_t n = 0; n < ours.size(); ++n) {
                        to[n] = concat(b.skinning[n], invert(ours[n].pose_to_bone));
                    }
                    const anim::SkeletonMorph m = anim::morph_skeletons(theirs, from, ours, to, t);
                    a.skinning = formats::mdl_skinning_matrices(theirs, m.from);
                    b.skinning = formats::mdl_skinning_matrices(ours, m.to);
                };
                if (player_ && player_->morphing && player_->twin == index && inst.posed) {
                    morph(instances_[player_->instance], inst, player_->morph);
                } else {
                    // A body drawn only as a shadow moves on past its events unfired.
                    const std::size_t fired = anim_events_.size();
                    collect_events(inst, body ? kPlayerBody : view ? kViewModel : inst.entity, time);
                    if (inst.shadow_only) {
                        anim_events_.resize(fired);
                    }
                }
                // A boss and its double (set_shape_change) likewise, as the
                // later of the two is posed. Both play, so each frame starts
                // from their own poses.
                for (const ShapeChange& c : shape_changes_) {
                    if (inst.entity < 0 || (inst.entity != c.from && inst.entity != c.into)) {
                        continue;
                    }
                    const std::int32_t partner = inst.entity == c.from ? c.into : c.from;
                    for (std::size_t o = 0; o < index; ++o) {
                        Instance& other = instances_[o];
                        if (other.entity == partner && !other.owner && other.player && other.in_view) {
                            morph(inst.entity == c.from ? inst : other, inst.entity == c.from ? other : inst, c.t);
                            break;
                        }
                    }
                }
            }
        }
        // (The player's body too while a cinematic poses it: set_player_body.)
        if (inst.player && inst.posed && (inst.entity >= 0 || !inst.extra_models.empty())) {
            fit_to_pose(inst);
        }
        // Playing a scene's model's sequence, a character is lit where its
        // body is, not where its entity stands. The original's SetupBones
        // (client.dll 0x100919c0) takes the lighting origin from the model's
        // illumposition where the entity stands only if its own model (or
        // what that includes) has the sequence; else from the middle of its
        // render bounds (GetRenderBoundsWorldspace), which C_BaseAnimating's
        // (0x10094350) makes then from the posed hitboxes. sp_theatre's
        // Regent sits in a box 400 units from the courtroom scene's spot, by
        // a light that lighting from the spot never picks: lit there, he was
        // black. A few a frame (sampling traces rays), every 16 units.
        if (inst.cinematic && inst.posed) {
            if (posed_relights < kPosedRelightsPerFrame) {
                const formats::Vec3 c = posed_center(inst);
                const auto& was = inst.lit_posed;
                if (!was || (c[0] - (*was)[0]) * (c[0] - (*was)[0]) + (c[1] - (*was)[1]) * (c[1] - (*was)[1]) +
                                    (c[2] - (*was)[2]) * (c[2] - (*was)[2]) >
                                256.0f) {
                    light_instance_at(inst, c, glm::degrees(std::atan2(inst.transform[1], inst.transform[0])));
                    if (inst.envmapped) {
                        inst.cubemap = materials_.nearest_cubemap(c);
                    }
                    inst.lit_posed = c;
                    ++posed_relights;
                }
            }
        } else if (inst.lit_posed) {
            // Out of the scene: lit where it stands again.
            const formats::Vec3 at{inst.transform[12], inst.transform[13], inst.transform[14]};
            const float yaw = glm::degrees(std::atan2(inst.transform[1], inst.transform[0]));
            light_instance(inst, at, yaw);
            if (inst.envmapped) {
                inst.cubemap = materials_.nearest_cubemap({at[0], at[1], at[2] + kLightingHeight});
            }
            inst.lit_at = at;
            inst.lit_yaw = yaw;
            if (player_ && &inst == &instances_[player_->instance]) {
                player_->lit_at = at;
                player_->lit_yaw = yaw;
            }
            inst.lit_posed.reset();
        }
        update_gaze(inst);
        if (inst.face.empty() && !faces_.empty()) {
            // A face given before this character was made.
            if (const auto f = faces_.find(inst.entity); f != faces_.end()) {
                inst.face = f->second;
                apply_flex(inst, inst.face);
            }
        }
        update_blink(inst, time);
        // StudioRender steps a piece as it draws the model, so only what the
        // view draws: not one hidden or outside the frustum (PVS alone kept
        // sp_theatre's Sheriff stepping as the courtroom scene slid him 300
        // units out of sight, and his coat caught on his legs for good).
        if (!inst.cloth.empty() && !inst.hidden && (!visible || visible->box(inst.mins, inst.maxs))) {
            // After a gap (unseen, or the first frame), settle as on the first frame.
            // New, or unseen for three frames: made anew (dt below 0).
            const bool anew = !inst.cloth_time || frame_ - inst.cloth_frame >= kClothDropFrames;
            update_cloth(inst, anew ? -1.0f : time - *inst.cloth_time);
            inst.cloth_time = time;
            inst.cloth_frame = frame_;
        }
    }
    // What the trails' copies are drawn from.
    for (Instance& inst : instances_) {
        if (inst.trail > 0 || !inst.past.empty()) {
            if (inst.in_view) {
                keep_past(inst, time);
            } else {
                inst.past.clear();
            }
        }
    }
    // The shadows of those seen, after posing (a ragdoll's and a scene
    // actor's are placed by their posed boxes). One out of sight keeps its
    // own as they were; seen again, it picks up from there.
    stats_.with_shadow = 0;
    if (shadows_on()) {
        // A few gather what theirs fall on each frame (kShadowGathersPerFrame),
        // beginning with the first that had to wait the frame before.
        shadow_gathers_left_ = frame_ <= 1 ? std::numeric_limits<int>::max() : kShadowGathersPerFrame;
        const std::size_t count = instances_.size();
        std::optional<std::size_t> waited;
        for (std::size_t k = 0; k < count; ++k) {
            const std::size_t i = (shadow_first_ + k) % count;
            Instance& inst = instances_[i];
            if (inst.in_view && !inst.hidden && casts_shadow(i) && !update_shadow(inst, time) && !waited) {
                waited = i;
            }
        }
        shadow_first_ = waited.value_or(0);
    }
    update_face(time);
}

void CharacterRenderer::update_wetness(
    float time, const std::function<std::optional<float>(const std::array<float, 3>&)>& rain) {
    // How far the head's top is above its highest bone, and the feet's
    // soles below their lowest.
    constexpr float kCrown = 8.0f, kSoles = 4.0f;
    for (Instance& inst : instances_) {
        if (inst.owner || inst.released || !inst.model || !inst.model->mdl) {
            continue;
        }
        const float dt = inst.wet_time >= 0.0f ? std::clamp(time - inst.wet_time, 0.0f, 1.0f) : 0.0f;
        inst.wet_time = time;
        // Where its top is: its highest bone posed; the first-person arms
        // wet all over (no height).
        std::array<float, 3> top{inst.transform[12], inst.transform[13], inst.transform[14] + 72.0f};
        float bottom = inst.transform[14];
        const auto& bones = inst.model->mdl->bones;
        if (inst.entity == kViewModel) {
            top = {inst.transform[12], inst.transform[13], inst.transform[14]};
            bottom = top[2];
        } else if (inst.posed && !bones.empty() && inst.skinning.size() >= bones.size()) {
            top[2] = -1e30f;
            bottom = 1e30f;
            for (std::size_t b = 0; b < bones.size(); ++b) {
                const auto p = bone_at(inst, b);
                if (p[2] > top[2]) {
                    top = p;
                }
                bottom = std::min(bottom, p[2]);
            }
            top[2] += kCrown;
            bottom -= kSoles;
        }
        // In its model's space, which the shader has.
        const glm::mat4 to_model = glm::inverse(glm::make_mat4(inst.transform.data()));
        const glm::vec4 high = to_model * glm::vec4(top[0], top[1], top[2], 1.0f);
        const glm::vec4 low = to_model * glm::vec4(top[0], top[1], bottom, 1.0f);
        inst.wet_top = high.z;
        inst.wet_height = std::max(high.z - low.z, 0.0f);
        if (const std::optional<float> r = rain(top)) {
            inst.wet.step(dt, *r);
        }
    }
    for (Instance& inst : instances_) {
        if (inst.owner && *inst.owner < instances_.size()) {
            const Instance& holder = instances_[*inst.owner];
            inst.wet = holder.wet;
            inst.wet_top = 0.0f;
            inst.wet_height = 0.0f; // Wet all over, as its holder's top.
        }
    }
}

void CharacterRenderer::fit_to_pose(Instance& inst) {
    const auto& bones = inst.model->mdl->bones;
    if (bones.empty() || inst.skinning.size() < bones.size()) {
        return;
    }
    formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (std::size_t b = 0; b < bones.size(); ++b) {
        const auto p = bone_at(inst, b);
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], p[k]);
            hi[k] = std::max(hi[k], p[k]);
        }
    }
    // The flesh round the bones, and the feet below the lowest of them.
    constexpr float kPad = 24.0f;
    for (int k = 0; k < 3; ++k) {
        lo[k] -= kPad;
        hi[k] += kPad;
    }
    inst.mins = lo;
    inst.maxs = hi;
    // Its leaves again only once it has moved a good way: a walk through
    // the tree each frame for every idle sway would be waste.
    bool moved = false;
    for (int k = 0; k < 3; ++k) {
        moved = moved || std::abs(lo[k] - inst.fitted_mins[k]) > 16.0f || std::abs(hi[k] - inst.fitted_maxs[k]) > 16.0f;
    }
    if (moved) {
        inst.fitted_mins = lo;
        inst.fitted_maxs = hi;
        inst.leaves = formats::leaves_in_box(bsp_, lo, hi);
    }
}

void CharacterRenderer::collect_events(Instance& inst, std::int32_t entity, float time) {
    const auto fire = [&](const formats::MdlEvent& ev, const std::string& label) {
        if (ev.id == anim::kEventPhysicsChainOff || ev.id == anim::kEventPhysicsChainOn) {
            // The chain starting at the bone it names, off or on again
            // (vampire.dll's TurnOffPhysicsChain and TurnOnPhysicsChain):
            // it fades out to the animation, or back in.
            const auto& bones = inst.model->mdl->bones;
            for (std::size_t b = 0; inst.chains && b < bones.size(); ++b) {
                if (formats::iequals(bones[b].name, ev.options)) {
                    if (const std::int32_t c = inst.chains->find(static_cast<std::int32_t>(b)); c >= 0 && c < 32) {
                        const std::uint32_t bit = 1u << c;
                        inst.chains_off = ev.id == anim::kEventPhysicsChainOff ? inst.chains_off | bit
                                                                                : inst.chains_off & ~bit;
                    }
                    break;
                }
            }
        }
        anim_events_.push_back({entity, ev.id, ev.options, label});
    };
    // An NPC's gestures' events, as each layer's cycle passes them
    // (CBaseAnimatingOverlay::DispatchAnimEvents, vampire.dll 0x10098c80,
    // after the sequence's: each of its four layers, CAnimationLayer's
    // 0x10098cd0, an event from where the layer was to where it is; one at
    // its cycle 0 fires as it begins). Only the server's events, under 5000
    // (0x10098d49): the client fires its own for the sequence alone. The
    // player's body and the view model leave their layers' events to their
    // own code.
    if (entity >= 0) {
        const std::vector<anim::AnimationPlayer::Layer> layers = inst.player->layers(time);
        std::vector<Instance::LayerEvents> kept;
        for (const auto& l : layers) {
            Instance::LayerEvents seen{l.file, l.sequence, l.start, -1.0f};
            for (const Instance::LayerEvents& e : inst.layer_events) {
                if (e.file == l.file && e.sequence == l.sequence && e.start == l.start) {
                    seen = e;
                }
            }
            const formats::MdlSequence& seq = l.file->sequences[l.sequence];
            if (!seq.events.empty() && l.cycle != seen.cycle) {
                anim::events_between(seq, seen.cycle, l.cycle, false, [&](const formats::MdlEvent& ev) {
                    if (ev.id < 5000) {
                        fire(ev, seq.label);
                    }
                });
            }
            seen.cycle = l.cycle;
            kept.push_back(seen);
        }
        inst.layer_events = std::move(kept);
    }
    const auto current = inst.player->current();
    if (!current) {
        return;
    }
    const float cycle = inst.player->cycle(time);
    if (current->file != inst.event_file || current->sequence != inst.event_sequence ||
        current->start != inst.event_start) {
        // A new sequence, or the same played again (a scripted gunman's
        // post-idle, submachinegun_attack, its shot's event 3031 at cycle 0):
        // from its start (a crowd's idle started part-way skips what it
        // started past).
        inst.event_file = current->file;
        inst.event_sequence = current->sequence;
        inst.event_start = current->start;
        inst.event_cycle = cycle < 0.5f ? -1.0f : cycle; // Below 0: those at cycle 0 fire too.
    }
    const formats::MdlSequence& seq = current->file->sequences[current->sequence];
    if (!seq.events.empty() && cycle != inst.event_cycle) {
        anim::events_between(seq, inst.event_cycle, cycle, current->looping,
                             [&](const formats::MdlEvent& ev) { fire(ev, seq.label); });
    }
    inst.event_cycle = cycle;
}

void CharacterRenderer::update_cloth(Instance& inst, float dt) {
    const Model& model = *inst.model;
    const formats::MdlMatrix to_world = rows_of(inst.transform);
    const auto bone_to_world = [&](std::int32_t bone) -> std::optional<formats::MdlMatrix> {
        if (bone < 0 || static_cast<std::size_t>(bone) >= inst.skinning.size()) {
            return std::nullopt;
        }
        return concat(to_world, inst.skinning[static_cast<std::size_t>(bone)]);
    };
    // The model's capsules and spheres, moved by their bones (StudioRender.dll
    // 0x2c014a00), then the player's capsule (not in its own body's cloth).
    std::vector<anim::ClothCapsule> capsules;
    for (const ClothCapsule& c : model.cloth_capsules) {
        if (const auto m = bone_to_world(c.bone)) {
            capsules.push_back({transform(*m, c.bind.start), transform(*m, c.bind.end), c.bind.radius, 0});
        }
    }
    const auto index = static_cast<std::size_t>(&inst - instances_.data());
    const bool own = player_ && (index == player_->instance || (player_->twin && index == *player_->twin));
    // *OpenBL's:* not in the cloth of whom the player holds (PlayerBody::held).
    if (cloth_player_ && !own && !(cloth_held_ >= 0 && inst.entity == cloth_held_)) {
        const auto& [feet, yaw] = *cloth_player_;
        const float r = glm::radians(yaw);
        const anim::Vec3 at{feet[0] + kClothPlayerAhead * std::cos(r), feet[1] + kClothPlayerAhead * std::sin(r),
                            feet[2]};
        capsules.push_back({at, {at[0], at[1], at[2] + kClothPlayerHeight}, kClothPlayerRadius, 1});
    }
    std::vector<anim::ClothSphere> spheres;
    for (const ClothSphere& s : model.cloth_spheres) {
        if (const auto m = bone_to_world(s.bone)) {
            spheres.push_back({transform(*m, s.bind.centre), s.bind.radius});
        }
    }
    // Drawn in the model's space: the positions and normals brought back.
    const glm::mat4 to_model = glm::inverse(glm::make_mat4(inst.transform.data()));
    const glm::mat3 turn_back(to_model);
    const std::size_t n = model.cloth_particles;
    inst.cloth_data.assign(n * 8, 0.0f);
    for (std::size_t p = 0; p < model.cloth.size(); ++p) {
        const ClothPiece& piece = model.cloth[p];
        const std::vector<anim::Vec3> skinned = world_particles(inst.skinning, to_world, piece.particles);
        if (dt < 0.0f) {
            inst.cloth[p].restart(skinned);
        } else {
            inst.cloth[p].update(dt, skinned, capsules, spheres);
        }
        const auto& positions = inst.cloth[p].positions();
        const auto normals = inst.cloth[p].normals();
        for (std::size_t i = 0; i < positions.size(); ++i) {
            const std::size_t slot = piece.first_slot + i;
            const glm::vec4 at = to_model * glm::vec4(positions[i][0], positions[i][1], positions[i][2], 1.0f);
            glm::vec3 normal = turn_back * glm::vec3(normals[i][0], normals[i][1], normals[i][2]);
            if (const float len = glm::length(normal); len > 0.0f) {
                normal /= len;
            }
            for (glm::length_t k = 0; k < 3; ++k) {
                inst.cloth_data[slot * 4 + static_cast<std::size_t>(k)] = at[k];
                inst.cloth_data[(n + slot) * 4 + static_cast<std::size_t>(k)] = normal[k];
            }
        }
    }
}

bool CharacterRenderer::casts_shadow(std::size_t index) const {
    // The first-person weapon and its hands cast none (OpenBL's: their
    // shadow floated before the player); the body, drawn only as a shadow
    // in first person, casts the player's.
    const Instance& inst = instances_[index];
    return !view_ || (index != view_->instance && (!inst.owner || *inst.owner != view_->instance));
}

void CharacterRenderer::draw_pass(rhi::CommandList& cmd, const std::array<float, 16>& vp,
                                  const CharacterDrawSettings& settings, bool translucent) {
    for (const Instance& inst : instances_) {
        if (!inst.hidden && !inst.shadow_only && (!settings.visibility || settings.visibility->object(inst.leaves, inst.mins, inst.maxs))) {
            draw_instance(cmd, vp, settings, inst, translucent);
        }
    }
}

void CharacterRenderer::draw_instance(rhi::CommandList& cmd, const std::array<float, 16>& vp,
                                      const CharacterDrawSettings& settings, const Instance& inst, bool translucent,
                                      bool shadow_build, const std::array<float, 4>* overlay,
                                      const rhi::Pipeline* overlay_pipeline, const RenderMaterial* forced,
                                      const Refraction* refraction, const Ghost* ghost) {
    // Where it is drawn, and posed how (a trail's copy: as it was).
    const std::array<float, 16>& shown_place = ghost ? ghost->transform : inst.transform;
    const std::vector<formats::MdlMatrix>& shown_pose = ghost ? ghost->skinning : inst.skinning;
    const float shown_alpha = ghost ? ghost->alpha : inst.alpha;
    const glm::mat4 view_projection = glm::make_mat4(vp.data());
    std::vector<float> data;
    {
        // Burning (set_burn): every mesh in BurnPeel, opaque and alpha-tested
        // (the material callback gives each one with a $basetexture the one
        // material), nothing over it.
        const bool burning = inst.burn_start.has_value() && !overlay && !forced && !refraction;
        if (burning && inst.burn_fade <= 0.0f) {
            return; // Wholly peeled: the noise's alpha (at most 33/255) is under the test's 0.35.
        }
        // Fading (the player as the camera nears, a corpse going): all of it
        // blended in the translucent pass, sorted with the world's and the
        // props' translucent things, as client.dll's IsTransparent has the
        // player while 0.01 < alpha < 1 (0x100a5930). Drawn in the opaque
        // pass, it left no depth, and a translucent rug behind it went over it.
        const bool fade_pass = shown_alpha < 1.0f && !shadow_build && !overlay && !forced && !refraction && !burning;
        // See-through hair in two parts (OpenBL's; render/hair_parts.hpp):
        // such a mesh is drawn in both passes, its solid part as a cut-out
        // here and in the body's silhouette, the rest blended. Not while the
        // body fades or burns, when all of it is drawn one way.
        const bool hair_parts = settings.solid_hair && !burning && !fade_pass && !forced && !refraction;
        const auto in_pass = [&](const RenderMaterial& m) {
            return burning ? !translucent
                           : (hair_parts && m.hair_blended) || (m.translucent || fade_pass) == translucent;
        };
        bool any = forced != nullptr;
        for (const Mesh& mesh : inst.model->skins[inst.skin]) {
            any = any || in_pass(*mesh.material);
        }
        if (!any) {
            return;
        }
        // Shader data: ambient cube (6 float4), then 3 float4 rows per bone,
        // then the material params of each mesh drawn in this pass.
        data.assign(8 * 4 + shown_pose.size() * 12, 0.0f);
        Fog view_fog = settings.fog;
        if (view_fog.feeding != Fog::Feeding::None) {
            // The feeding view's light in model space, and who keeps their colour.
            const auto light = transform(invert(rows_of(shown_place)), view_fog.color);
            view_fog.color = {light[0], light[1], light[2]};
            const std::size_t self = static_cast<std::size_t>(&inst - instances_.data());
            const std::size_t whose = inst.owner ? *inst.owner : self;
            if ((player_ && whose == player_->instance) || (view_ && whose == view_->instance) ||
                (settings.feeding_victim >= 0 && whose < instances_.size() &&
                 instances_[whose].entity == settings.feeding_victim)) {
                view_fog.feeding = Fog::Feeding::Colour;
            } else if (whose < instances_.size() &&
                       instances_[whose].transform[14] > view_fog.feeding_feet + Fog::kFeedingRise) {
                return; // Someone on a balcony, or a roof.
            }
        }
        const auto fog = view_fog.rows(); // Elements 6 and 7.
        std::copy(fog.begin(), fog.end(), data.begin() + 24);
        for (std::size_t f = 0; f < 6; ++f) {
            for (std::size_t c = 0; c < 3; ++c) {
                data[f * 4 + c] = inst.shown.cube.color[f][c] * inst.tint[c] * settings.light_scale;
            }
        }
        // The cube's axes over the model's, in its faces' fourth floats: the
        // x and y rows of the model's turn when the cube lies along the
        // world's axes, the model's own x and y when along its own (the
        // shader takes the third from the two).
        if (inst.shown_world) {
            const auto& t = shown_place;
            for (std::size_t c = 0; c < 3; ++c) {
                const float length = std::hypot(t[c * 4], t[c * 4 + 1], t[c * 4 + 2]);
                data[c * 4 + 3] = length > 0.0f ? t[c * 4] / length : (c == 0 ? 1.0f : 0.0f);
                data[(3 + c) * 4 + 3] = length > 0.0f ? t[c * 4 + 1] / length : (c == 1 ? 1.0f : 0.0f);
            }
        } else {
            data[0 * 4 + 3] = 1.0f;
            data[4 * 4 + 3] = 1.0f;
        }
        for (std::size_t b = 0; b < shown_pose.size(); ++b) {
            std::memcpy(&data[32 + b * 12], shown_pose[b].data(), 12 * sizeof(float));
        }
        const bool fading = shown_alpha < 1.0f && !shadow_build;
        // A forced material given an alpha blends by it, though it names no
        // $translucent, as Source's shaders do with a $alpha under 1
        // (Fortitude's sheen).
        const bool sheer = forced && forced == inst.forced && inst.forced_alpha && *inst.forced_alpha < 1.0f &&
                           !forced->translucent && !shadow_build;
        std::vector<std::uint32_t> params_rows;
        std::vector<bool> iris_projected;
        std::optional<glm::vec3> target;
        if (inst.view_target) {
            const auto t = transform(invert(rows_of(shown_place)), *inst.view_target);
            target = glm::vec3(t[0], t[1], t[2]);
        }
        for (const Mesh& mesh : inst.model->skins[inst.skin]) {
            const RenderMaterial& material = forced ? *forced : *mesh.material;
            const std::uint32_t index = material.params_index;
            MaterialParams p = settings.material_params && index < settings.material_params->size()
                                   ? (*settings.material_params)[index]
                                   : MaterialParams{};
            if (forced && forced == inst.forced && inst.forced_alpha) {
                p.color[3] = *inst.forced_alpha; // (set_material_override's alpha.)
            }
            if (sheer) {
                p.envmap_tone[2] = -kSheerSoften;
                p.envmap_tone[0] *= kSheerSaturation;
            }
            if (fading) {
                p.color[3] *= shown_alpha;
            }
            // An eye: its iris turned to where it looks, in the rows of the
            // second texture's transform (which the eyes shader has not).
            const auto pose = mesh.eyeball && material.eyes
                                  ? eyeball_pose(shown_pose, inst.model->mdl->bones, *mesh.eyeball)
                                  : std::nullopt;
            if (pose) {
                std::tie(p.transform2_u, p.transform2_v) = iris_rows(*pose, *mesh.eyeball, target);
                // The eyeball itself, for its lighting and its glints
                // (skinned.hlsl's eye_glint): its centre and radius, and the
                // way it looks, in the rows of the environment map's tint
                // and tone (which the eyes shader has not either).
                const EyeAim aim = aim_eye(*pose, mesh.eyeball->z_offset, target);
                p.envmap_tint = {pose->origin.x, pose->origin.y, pose->origin.z,
                                 mesh.eyeball->radius > 0.0f ? mesh.eyeball->radius : 0.5f};
                p.envmap_tone = {aim.forward.x, aim.forward.y, aim.forward.z, 0.0f};
            }
            if (material.teeth) {
                p.transform2_u = teeth_row(material, *inst.model->mdl, shown_pose, shown_place, inst.mouth_open);
            }
            iris_projected.push_back(pose.has_value());
            params_rows.push_back(static_cast<std::uint32_t>(data.size() / 4));
            const auto* f = reinterpret_cast<const float*>(&p);
            data.insert(data.end(), f, f + sizeof(p) / sizeof(float));
        }
        // The body's decals (opaque pass): their material params rows too.
        // (A fading body's go with it into the translucent pass, at its alpha.)
        const bool decals = (!translucent || fade_pass) && !shadow_build && !overlay && !forced &&
                            !inst.decals.empty() && inst.decals_model == inst.model;
        std::vector<std::uint32_t> decal_rows;
        if (decals) {
            for (const BodyDecal& d : inst.decals) {
                const std::uint32_t index = d.material->params_index;
                MaterialParams p = settings.material_params && index < settings.material_params->size()
                                       ? (*settings.material_params)[index]
                                       : MaterialParams{};
                if (fading) {
                    p.color[3] *= shown_alpha; // Their blend's alpha (skinned.hlsl's translucent branch).
                }
                p.color[3] *= d.opacity;
                decal_rows.push_back(static_cast<std::uint32_t>(data.size() / 4));
                const auto* f = reinterpret_cast<const float*>(&p);
                data.insert(data.end(), f, f + sizeof(p) / sizeof(float));
            }
        }
        std::uint32_t flex_base = 0;
        if (!inst.flex_deltas.empty() &&
            (data.size() + inst.flex_deltas.size()) * sizeof(float) <= rhi::kMaxShaderDataSize) {
            flex_base = static_cast<std::uint32_t>(data.size() / 4);
            data.insert(data.end(), inst.flex_deltas.begin(), inst.flex_deltas.end());
        }
        PushConstants pc{};
        pc.flex_base = flex_base;
        constexpr std::size_t kDynamicFloats = kMaxDynamicLights * kDynamicLightFloats;
        // The conversation face: in the passes that draw the body as it is.
        const float face_weight =
            settings.face && face_.weight > 0.0f && face_.entity >= 0 && !shadow_build && !overlay && !forced &&
                    !refraction && !burning && !fade_pass && &inst == instance_of(face_.entity)
                ? face_.weight
                : 0.0f;
        bool face_map = false; // Its key light's rows are in the lights block.
        // It shades itself (OpenBL's; render/self_shadow.hpp): in the same passes.
        const bool self_pass = settings.self_shadows && settings.pixel_light && inst.shadow && !shadow_build &&
                               !overlay && !forced && !refraction && !burning && !fade_pass;
        bool self_maps = false; // Some shadow light's rows are in the lights block.
        if ((data.size() + kEasedLights * kLocalLightRowFloats + kDynamicFloats + 24 + kLampReceiverFloats +
             kSelfFloats) *
                sizeof(float) <=
            rhi::kMaxShaderDataSize) {
            pc.lights_block = static_cast<std::uint32_t>(data.size() / 4);
            // The local lights, each at its weight (EasedLighting) and tinted.
            for (const EasedLighting::Light& l : inst.shown.lights) {
                LocalLight light = l.light;
                const float moved = settings.fires ? 1.0f + fire_wave(*settings.fires, light) : 1.0f; // OpenBL's.
                for (std::size_t c = 0; c < 3; ++c) {
                    light.color[c] *= l.weight * inst.tint[c] * moved;
                }
                const auto row = pack_local_light(light, shown_place, settings.light_scale);
                data.insert(data.end(), row.begin(), row.end());
            }
            // The dynamic lights after them, in model space (the transposed
            // rotation: column k of the transform is model axis k).
            const auto& m = shown_place;
            auto dynamic = pack_dynamic_lights(settings.dynamic_lights, settings.light_scale, {m[12], m[13], m[14]},
                                               {{{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}}});
            for (std::size_t l = 0; l < kMaxDynamicLights; ++l) {
                for (std::size_t c = 0; c < 3; ++c) {
                    dynamic[l * kDynamicLightFloats + 4 + c] *= inst.tint[c]; // (Its rendercolor.)
                }
            }
            // OpenBL's: a light the walls stop (render/light_walls.hpp) lights
            // the character by the share of it that reaches them, low or
            // high on them, whichever gets more (their origin is at their
            // feet, a view model's at the eye).
            if (settings.light_walls && settings.dynamic_lights) {
                for (std::size_t l = 0; l < std::min(settings.dynamic_lights->size(), kMaxDynamicLights); ++l) {
                    const std::shared_ptr<const LightWalls>& walls = (*settings.light_walls)[l];
                    const DynamicLight& light = (*settings.dynamic_lights)[l];
                    const float dx = light.origin[0] - m[12], dy = light.origin[1] - m[13],
                                dz = light.origin[2] - (m[14] + 36.0f);
                    const float within = light.radius + 80.0f;
                    if (!walls || dx * dx + dy * dy + dz * dz > within * within) {
                        continue;
                    }
                    const float share = std::max(light_walls_reach(*walls, {m[12], m[13], m[14] + 8.0f}),
                                                 light_walls_reach(*walls, {m[12], m[13], m[14] + 48.0f}));
                    for (std::size_t c = 0; c < 3; ++c) {
                        dynamic[l * kDynamicLightFloats + 4 + c] *= share;
                    }
                }
            }
            data.insert(data.end(), dynamic.begin(), dynamic.end());
            // Then the eye in model space (OpenBL's skin and eyes shading).
            const glm::vec4 eye = glm::inverse(glm::make_mat4(m.data())) *
                                  glm::vec4(settings.eye[0], settings.eye[1], settings.eye[2], 1.0f);
            // (Its fourth: how much of the conversation face shows, for the eyes and lenses.)
            data.insert(data.end(), {eye.x, eye.y, eye.z, face_weight});
            // Then how wet (OpenBL's wet characters): skin, cloth, and the top
            // and height (model z) the water runs down from.
            data.insert(data.end(), {inst.wet.skin, inst.wet.cloth, inst.wet_top, inst.wet_height});
            // Then the conversation face's shadow (OpenBL's; render/face_shadow.hpp):
            // the key light's clip x, y and w rows from the model's space, and
            // (how much of that light a shadowed pixel loses, 0 none; which of
            // the local lights above it is; 0; the map's texels a side).
            std::array<float, 16> face_rows{};
            if (face_weight > 0.0f && face_.drawn && settings.pixel_light) {
                int slot = -1;
                float most = 0.0f;
                for (std::size_t l = 0; l < inst.shown.lights.size(); ++l) {
                    const EasedLighting::Light& shown = inst.shown.lights[l];
                    if (shown.light.type != LocalLight::Type::None && shown.weight > most &&
                        same_light(shown.light, face_.key)) {
                        slot = static_cast<int>(l);
                        most = shown.weight;
                    }
                }
                if (slot >= 0) {
                    const glm::mat4 to_light = glm::make_mat4(face_.view_projection.data()) * glm::make_mat4(m.data());
                    for (int k = 0; k < 4; ++k) {
                        face_rows[static_cast<std::size_t>(k)] = to_light[k][0];
                        face_rows[4 + static_cast<std::size_t>(k)] = to_light[k][1];
                        face_rows[8 + static_cast<std::size_t>(k)] = to_light[k][3];
                    }
                    face_rows[12] = face_.shade * face_weight;
                    face_rows[13] = static_cast<float>(slot);
                    face_rows[14] = 0.0f;
                    face_rows[15] = static_cast<float>(kFaceMapSize);
                    face_map = true;
                }
            }
            data.insert(data.end(), face_rows.begin(), face_rows.end());
            // Then the lamps' shadows on the body (OpenBL's; render/lamp_receiver.hpp):
            // which of the local lights above are lamps that cast, and
            // each such lamp's view from the model's space.
            std::array<float, kLampReceiverFloats> lamp_rows{};
            if (settings.lamp_shadows && !shadow_build) {
                CubeLampList in_cube = inst.shown.in_cube; // As the cube's faces are drawn.
                for (CubeLamp& l : in_cube) {
                    for (std::size_t c = 0; c < 3; ++c) {
                        l.arriving[c] *= inst.tint[c] * settings.light_scale;
                    }
                }
                lamp_rows = lamp_receiver_rows(*settings.lamp_shadows, m,
                                               lamps_lights(*settings.lamp_shadows, shown_lights(inst.shown)), in_cube);
            }
            data.insert(data.end(), lamp_rows.begin(), lamp_rows.end());
            // Then its own shadows on its body (OpenBL's; render/self_shadow.hpp):
            // for each of its shadow lights whose depth map was drawn this
            // frame, that light's view from the model's space, how much of
            // the light a shadowed pixel loses and which of the local
            // lights above it is.
            std::array<float, kSelfFloats> self_rows_all{};
            if (self_pass) {
                const float ex = shown_place[12] - settings.eye[0], ey = shown_place[13] - settings.eye[1],
                            ez = shown_place[14] + kCharacterCentre - settings.eye[2];
                const float reach = self_reach(std::sqrt(ex * ex + ey * ey + ez * ez), settings.self_zoom);
                for (std::size_t k = 0; k < kShadowLights; ++k) {
                    const ShadowLight& l = inst.shadow->lights[k];
                    if (!l.drawn || l.self * reach <= 0.0f || !l.depth) {
                        continue;
                    }
                    int slot = -1;
                    float most = 0.0f;
                    for (std::size_t j = 0; j < inst.shown.lights.size(); ++j) {
                        const EasedLighting::Light& shown = inst.shown.lights[j];
                        if (shown.light.type != LocalLight::Type::None && shown.weight > most &&
                            same_light(shown.light, l.light)) {
                            slot = static_cast<int>(j);
                            most = shown.weight;
                        }
                    }
                    if (slot < 0) {
                        continue;
                    }
                    const auto rows = self_rows(glm::make_mat4(l.view_projection.data()) * glm::make_mat4(m.data()),
                                                l.self * reach, slot, kShadowSize);
                    std::copy(rows.begin(), rows.end(),
                              self_rows_all.begin() + static_cast<std::ptrdiff_t>(k * kSelfRowFloats));
                    self_maps = true;
                }
            }
            if (self_pass && settings.self_shadows_shown) {
                self_rows_all[14] = 1.0f; // (The first map's row: drawn as what is kept.)
            }
            data.insert(data.end(), self_rows_all.begin(), self_rows_all.end());
        } else {
            for (std::size_t f = 0; f < 6; ++f) {
                for (std::size_t c = 0; c < 3; ++c) {
                    data[f * 4 + c] = inst.shown.folded.color[f][c] * inst.tint[c] * settings.light_scale;
                }
            }
        }
        if (!inst.cloth_data.empty() &&
            (data.size() + inst.cloth_data.size()) * sizeof(float) <= rhi::kMaxShaderDataSize) {
            pc.cloth_base = static_cast<std::uint32_t>(data.size() / 4);
            pc.cloth_count = inst.model->cloth_particles;
            data.insert(data.end(), inst.cloth_data.begin(), inst.cloth_data.end());
        }
        if (settings.envmaps && (inst.envmapped || (forced && forced->envmap) || face_weight > 0.0f) &&
            (data.size() + 16) * sizeof(float) <= rhi::kMaxShaderDataSize) {
            pc.envmap_block = static_cast<std::uint32_t>(data.size() / 4);
            // (Its fourth: whether the lamps leave highlights on what shines, OpenBL's.)
            data.insert(data.end(), {settings.eye[0], settings.eye[1], settings.eye[2],
                                     settings.lamp_highlights && settings.pixel_light ? 1.0f : 0.0f});
            for (std::size_t r = 0; r < 3; ++r) {
                for (std::size_t c = 0; c < 4; ++c) {
                    data.push_back(shown_place[c * 4 + r]); // Column-major.
                }
            }
        }
        // A refraction's tint, its own row.
        std::uint32_t tint_row = 0;
        if (refraction && forced) {
            tint_row = static_cast<std::uint32_t>(data.size() / 4);
            data.insert(data.end(), {forced->refract_tint[0], forced->refract_tint[1], forced->refract_tint[2],
                                     refraction->strength});
        }
        glm::mat4 mvp = view_projection * glm::make_mat4(shown_place.data());
        if (view_ && (&inst == &instances_[view_->instance] || (inst.owner && *inst.owner == view_->instance))) {
            // The view model and its hands in the nearest tenth of the depth,
            // as Source draws view models (its depth range 0 to 0.1;
            // 0.9 to 1 here, reversed: projection.hpp): over
            // the world, never into a wall (the lockpick's left hand lies
            // flat on the door, as footage of the original shows it).
            for (int c = 0; c < 4; ++c) {
                mvp[c][2] = 0.9f * mvp[c][3] + 0.1f * mvp[c][2];
            }
        }
        std::memcpy(pc.mvp, glm::value_ptr(mvp), sizeof(pc.mvp));
        for (std::size_t k = 0; k < 4; ++k) {
            pc.model_z[k] = shown_place[k * 4 + 2]; // Column-major: row 2.
        }

        const rhi::Pipeline* bound = nullptr;
        // The data placed once, bound again at each pipeline change and for
        // each decal (a copy for each ran out of the frame's shader data in
        // fights: up to 50 decals a body).
        std::optional<rhi::ShaderDataRef> placed;
        const auto bind_data = [&] {
            if (placed) {
                cmd.bind_shader_data(*placed);
            } else {
                placed = cmd.set_shader_data(data.data(), data.size() * sizeof(float));
            }
        };
        // Turning into its next LOD (OpenBL's, as the props do): both
        // drawn, each over the samples the other leaves, in every pass that
        // draws the body over itself, so that they agree, by the pipelines
        // whose shader writes the samples (lod_pipeline). Not for its
        // shadow's depth, nor while it fades (it is drawn whole then).
        const std::uint32_t lod_share =
            shadow_build || shown_alpha < 1.0f || inst.lod_next <= 0.0f
                ? 0u
                : std::clamp(static_cast<std::uint32_t>(inst.lod_next * 64.0f + 0.5f), 1u, 63u);
        std::size_t mesh_index = 0;
        for (const Mesh& mesh : inst.model->skins[inst.skin]) {
            const RenderMaterial& m = forced ? *forced : *mesh.material;
            const bool projected = iris_projected[mesh_index];
            pc.params_row = params_rows[mesh_index++];
            if (!inst.model->shows(mesh, inst.body) || (!forced && !in_pass(m))) {
                continue;
            }
            // Of hair in two parts: the solid part in the passes that draw
            // the opaque meshes, the blended part in the translucent one.
            const bool two_parts = hair_parts && m.hair_blended;
            const bool core = two_parts && !translucent;
            const bool blended = m.translucent && !core;
            const bool cut_out = m.alpha_test || core;
            const std::size_t blend_mode = burning ? 0 : !blended ? (fading || sheer ? 1 : 0) : (m.additive ? 2 : 1);
            // Silhouettes: opaque and two-sided (the original's ShadowBuild material is $nocull).
            const rhi::Pipeline& plain = overlay        ? *overlay_pipeline
                                         : shadow_build ? *pipelines_[0][1]
                                         : refraction   ? *pipelines_[0][m.no_cull ? 1 : 0]
                                                        : *pipelines_[blend_mode][m.no_cull ? 1 : 0];
            const rhi::Pipeline* const turning = lod_share ? lod_pipeline(plain) : nullptr;
            const std::uint32_t mesh_share = turning ? lod_share : 0u;
            const rhi::Pipeline& pipeline = turning ? *turning : plain;
            if (&pipeline != bound) {
                cmd.set_pipeline(pipeline);
                cmd.set_vertex_buffer(*inst.model->vertices);
                cmd.set_index_buffer(*inst.model->indices);
                bind_data();
                bound = &pipeline;
            }
            // (The blended part's reference is negated: skinned.hlsl's fringe_test.
            // The solid part keeps the sharpened edge at every size, which
            // the blended part's own edge is laid against.)
            pc.alpha_ref = core ? kHairCore : two_parts ? -kHairCore : shader_alpha_ref(m);
            pc.flags = (cut_out ? kAlphaTest : 0) | ((m.unlit || settings.fullbright) ? kUnlit : 0) |
                       (m.self_illum ? kSelfIllum : 0) | (blended ? kTranslucent : 0) | (m.eyes ? kEyes : 0) |
                       (m.additive ? kAdditive : 0) | (m.bumpmap && settings.bumpmaps ? kBump : 0) |
                       (m.shipped_bumpmap && settings.hand_maps && settings.pixel_light && settings.bumpmaps ? kBump : 0) |
                       (m.detail ? kDetail : 0) | (fading || sheer ? kFade : 0) | (m.eyes && projected ? kIrisProjected : 0) |
                       (m.teeth ? kTeeth : 0) | (m.eyes_vampire ? kVampire : 0);
            if (settings.pixel_light && !(m.unlit || settings.fullbright)) {
                pc.flags |= kPixelLight;
            }
            if (settings.skin && pc.lights_block != 0 && !m.translucent && (m.skin != 0 || m.eyes)) {
                pc.flags |= kSkin | (m.skin == 2 ? kSkinHead : 0);
                if (settings.kindred_skin && !m.eyes && (inst.owner ? instances_[*inst.owner].kindred : inst.kindred)) {
                    pc.flags |= kKindred;
                }
            }
            // (Both parts of such hair are wet alike, or its ends would stay dry.)
            if (settings.wet && pc.lights_block != 0 && (!m.translucent || two_parts) && !m.eyes &&
                (m.skin != 0 || m.hair || two_parts) && (inst.wet.skin > 0.0f || inst.wet.cloth > 0.0f)) {
                pc.flags |= kWet | ((m.hair || two_parts) ? kHair : 0) | (m.skin == 2 ? kSkinHead : 0);
            }
            if (shadow_build) {
                pc.flags = (cut_out ? kAlphaTest : 0) | kShadowBuild;
            }
            if (overlay) {
                // The eyes keep their own look; the rest in the one colour.
                if (m.eyes) {
                    continue;
                }
                pc.flags = ((*overlay)[3] >= 0.5f ? (cut_out ? kAlphaTest : 0) : pc.flags) | kOverlay;
                std::copy(overlay->begin(), overlay->end(), pc.overlay);
            }
            const rhi::BindGroup* group = mesh.frame_bind_groups.empty()
                                              ? mesh.bind_group.get()
                                              : mesh.frame_bind_groups[m.base_frame % mesh.frame_bind_groups.size()].get();
            if (forced) {
                // Its own textures, reflecting the cube map nearest the body.
                const rhi::Texture* cube = !m.envmap           ? nullptr
                                           : !m.envmap_nearest ? m.envmap
                                           : inst.cubemap      ? inst.cubemap
                                                               : materials_.nearest_cubemap(
                                                                     {shown_place[12], shown_place[13],
                                                                      shown_place[14] + kLightingHeight});
                auto& g = forced_groups_[{forced, cube}];
                if (!g) {
                    const rhi::Texture* textures[] = {m.base,
                                                      m.base2,
                                                      cube ? cube : materials_.black_cube(),
                                                      m.envmap_mask ? m.envmap_mask : materials_.white(),
                                                      m.bumpmap ? m.bumpmap : materials_.white(),
                                                      m.detail ? m.detail : materials_.white()};
                    g = material_group(textures);
                }
                group = g.get();
                if (m.envmap && pc.envmap_block != 0) {
                    pc.flags |= kEnvmap | (static_cast<std::uint32_t>(m.envmap_mask_mode) << kEnvmapMaskShift);
                }
            } else if (m.envmap && pc.envmap_block != 0) {
                pc.flags |= kEnvmap | (static_cast<std::uint32_t>(m.envmap_mask_mode) << kEnvmapMaskShift);
                if (m.envmap_nearest && inst.cubemap && inst.cubemap != m.envmap) {
                    auto& g = mesh.cubemap_groups[inst.cubemap];
                    if (!g) {
                        const rhi::Texture* textures[] = {m.base, m.base2, inst.cubemap, m.envmap_mask,
                                                          m.bumpmap ? m.bumpmap : m.shipped_bumpmap ? m.shipped_bumpmap : materials_.white(),
                                                          m.detail ? m.detail : materials_.white()};
                        g = material_group(textures);
                    }
                    group = g.get();
                }
            }
            if (refraction && forced) {
                // What is behind it bent, tinted, its reflection added: the
                // eyes too (the original draws the whole body again).
                group = refraction->group;
                pc.flags = kRefract | (pc.envmap_block != 0 && m.envmap ? kEnvmap : 0);
                pc.overlay[0] = 1.0f / std::max(refraction->width, 1.0f);
                pc.overlay[1] = 1.0f / std::max(refraction->height, 1.0f);
                // The bend, as a share of the frame for a whole dudv value:
                // Refract_DX80 sets the bump matrix to $refractamount, times
                // 0.015 when over 0.1 (stdshader_dx8.dll 0x1000b5cd).
                pc.overlay[2] = m.refract_amount > 0.1f ? m.refract_amount * 0.015f : m.refract_amount;
                pc.overlay[3] = static_cast<float>(tint_row);
            }
            if (burning) {
                if (!mesh.burn_group) {
                    const rhi::Texture* textures[] = {m.base,
                                                      m.base,
                                                      materials_.black_cube(),
                                                      materials_.white(),
                                                      materials_.white(),
                                                      burn_texture_ ? burn_texture_ : materials_.white()};
                    mesh.burn_group = material_group(textures);
                }
                group = mesh.burn_group.get();
                pc.flags = shadow_build ? (kShadowBuild | kBurn) : (kBurn | (settings.fullbright ? kUnlit : 0));
                pc.overlay[0] = inst.burn_fade;
            }
            // What is lit as it is drawn, with its one set of textures.
            const bool as_lit = !m.unlit && !settings.fullbright && !m.self_illum && !m.additive &&
                                mesh.frame_bind_groups.empty();
            // It shades itself: such a mesh is drawn with its shadow
            // lights' depth maps among its textures. A see-through lens
            // takes no shadow, and nor does hair: its cards lie in layers
            // a texel of the map apart, and would shade each other in
            // patches that move as it swings. (It casts on the rest.)
            const Instance* const shades_itself =
                self_maps && as_lit && !(m.lens && blended) && !m.hair && !m.hair_blended ? &inst : nullptr;
            bool own_textures = false;
            if (face_weight > 0.0f) {
                // The conversation face. These passes leave pc.overlay free:
                // x says a lens, drawn with the cube map nearest the body; w
                // where the face's map is among this draw's textures: 1 the
                // second (what is lit), 2 the last (an eye, whose second is
                // its iris), 0 nowhere (a see-through lens).
                std::fill(std::begin(pc.overlay), std::end(pc.overlay), 0.0f);
                const bool lens = as_lit && m.lens && !m.envmap && pc.envmap_block != 0;
                const bool shaded = as_lit && face_map && !(m.eyes && m.detail) && !(m.lens && blended);
                if (lens || shaded) {
                    const float at[3] = {shown_place[12], shown_place[13], shown_place[14] + kLightingHeight};
                    const rhi::Texture* cube =
                        lens ? (inst.cubemap ? inst.cubemap : materials_.nearest_cubemap({at[0], at[1], at[2]}))
                        : m.envmap && pc.envmap_block != 0 && m.envmap_nearest && inst.cubemap ? inst.cubemap
                                                                                               : m.envmap;
                    const int map = !shaded ? 0 : m.eyes ? 2 : 1;
                    if (const rhi::BindGroup* own =
                            own_group(shades_itself, mesh, cube ? cube : materials_.black_cube(), map)) {
                        group = own;
                        own_textures = true;
                        pc.overlay[0] = lens ? 1.0f : 0.0f;
                        pc.overlay[3] = static_cast<float>(map);
                    }
                }
            }
            if (shades_itself && !own_textures) {
                const rhi::Texture* cube =
                    m.envmap && pc.envmap_block != 0 && m.envmap_nearest && inst.cubemap ? inst.cubemap : m.envmap;
                if (const rhi::BindGroup* own =
                        own_group(shades_itself, mesh, cube ? cube : materials_.black_cube(), 0)) {
                    group = own;
                }
            }
            cmd.set_bind_group(*group);
            const std::uint32_t flags = pc.flags;
            pc.flags = flags | (mesh_share << kLodBlendShift);
            cmd.push_constants(&pc, sizeof(pc));
            const auto [first, count] = mesh.range(inst.lod);
            if (count) {
                cmd.draw_indexed(count, first);
            }
            if (mesh_share) {
                pc.flags = flags | (mesh_share << kLodBlendShift) | kLodNext;
                cmd.push_constants(&pc, sizeof(pc));
                const auto [next_first, next_count] = mesh.range(inst.lod + 1u);
                if (next_count) {
                    cmd.draw_indexed(next_count, next_first);
                }
            }
        }
        if (face_weight > 0.0f) {
            std::fill(std::begin(pc.overlay), std::end(pc.overlay), 0.0f); // The decals are drawn without the face's map.
        }
        // Its decals over it: skinned as it is, alpha-blended or modulating.
        for (std::size_t i = 0; decals && i < inst.decals.size(); ++i) {
            const BodyDecal& d = inst.decals[i];
            const RenderMaterial& m = *d.material;
            cmd.set_pipeline(m.modulate ? *overlay_modulate_ : *pipelines_[1][0]);
            cmd.set_vertex_buffer(*d.vertices);
            cmd.set_index_buffer(*d.indices);
            bind_data();
            pc.params_row = decal_rows[i];
            pc.alpha_ref = m.alpha_ref;
            pc.flags = (m.alpha_test ? kAlphaTest : 0) | ((m.unlit || settings.fullbright) ? kUnlit : 0) | kTranslucent |
                       (m.modulate ? kModulate : 0) | (fading ? kFade : 0);
            cmd.set_bind_group(*d.bind_group);
            cmd.push_constants(&pc, sizeof(pc));
            for (const BodyDecal::Piece& piece : d.pieces) {
                if (inst.model->shows(piece.part, piece.choice, inst.body)) {
                    cmd.draw_indexed(piece.count, piece.first);
                }
            }
        }
    }
}

void CharacterRenderer::draw_refraction(rhi::CommandList& cmd, std::int32_t entity, const std::string& material,
                                        const rhi::Texture& behind, float width, float height, float strength,
                                        bool held) {
    const Instance* inst = instance_of(entity);
    if (!inst || inst->hidden || !inst->posed || !inst->model || inst->alpha <= 0.0f || strength <= 0.0f) {
        return;
    }
    const RenderMaterial& m = materials_.material(material);
    if (m.missing || !m.refract) {
        return;
    }
    const rhi::Texture* cube = !m.envmap           ? materials_.black_cube()
                               : !m.envmap_nearest ? m.envmap
                               : inst->cubemap     ? inst->cubemap
                                                   : materials_.nearest_cubemap({inst->transform[12], inst->transform[13],
                                                                                 inst->transform[14] + kLightingHeight});
    auto& group = refract_groups_[{m.dudv, &behind, cube}];
    if (!group) {
        // The dudv map in the base slot, the frame behind in the iris slot.
        const rhi::Texture* textures[] = {m.dudv ? m.dudv : materials_.white(), &behind, cube, materials_.white(),
                                          materials_.white(), materials_.white()};
        group = material_group(textures);
    }
    const Refraction r{group.get(), width, height, std::min(strength, 1.0f)};
    draw_instance(cmd, pass_view_projection_, pass_settings_, *inst, false, false, nullptr, nullptr, &m, &r);
    if (held) {
        // The weapon in its hand, the view model's hands: each the
        // character's too, as the original lists them (client.dll 0x100a1929).
        const auto index = static_cast<std::size_t>(inst - instances_.data());
        for (const Instance& item : instances_) {
            if (item.owner && *item.owner == index && !item.hidden && item.posed && item.model && !item.skinning.empty()) {
                draw_instance(cmd, pass_view_projection_, pass_settings_, item, false, false, nullptr, nullptr, &m, &r);
            }
        }
    }
}

void CharacterRenderer::draw_opaque(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                    const CharacterDrawSettings& settings) {
    ++draws_;
    while (!retired_decals_.empty() && draws_ - retired_decals_.front().second > 64) {
        retired_decals_.pop_front();
    }
    while (!retired_shadows_.empty() && draws_ - retired_shadows_.front().second > 64) {
        retired_shadows_.pop_front();
    }
    draw_pass(cmd, view_projection, settings, false);
    draw_shadows_on_characters(cmd, view_projection, settings);
}

void CharacterRenderer::draw_shadows_on_characters(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                                   const CharacterDrawSettings& settings) {
    // Soft and Complex: the blob (Simple) is for the ground. The feeding
    // view has none.
    if (!shadows_on() || shadow_mode_ == ShadowMode::Simple || settings.fog.feeding != Fog::Feeding::None) {
        return;
    }
    // A shadow reaches no farther than this from its character's feet:
    // its light's view holds kShadowRadius round it, widening behind it,
    // and it fades out over shadow.hlsl's kFade (192) past it.
    constexpr float kReach = 256.0f;
    const auto fog = settings.fog.rows();
    const auto in_view = [&](std::size_t i) {
        // The view model and what it holds are drawn in their own depth range.
        return view_ && (i == view_->instance || (instances_[i].owner && *instances_[i].owner == view_->instance));
    };
    const rhi::Pipeline* bound = nullptr;
    std::vector<float> data;
    static const std::vector<MovingShadowReceiver> kNone;
    const std::vector<MovingShadowReceiver>& moving = settings.moving_receivers ? *settings.moving_receivers : kNone;
    for (std::size_t c = 0; c < instances_.size(); ++c) {
        const Instance& caster = instances_[c];
        if (!caster.shadow || !caster.shadow->ready || caster.hidden) {
            continue;
        }
        const Shadow& s = *caster.shadow;
        // shadow.hlsl's: the fog, no contact shadow, five rows per light.
        std::array<float, 12 + 20 * kShadowLights> block{};
        std::copy(fog.begin(), fog.end(), block.begin());
        bool any = false;
        for (std::size_t k = 0; k < kShadowLights; ++k) {
            const ShadowLight& l = s.lights[k];
            if (l.weight > 0.0f && l.drawn) {
                std::copy(l.rows.begin(), l.rows.end(), block.begin() + 12 + 20 * static_cast<std::ptrdiff_t>(k));
                any = true;
            }
        }
        const bool shaped = settings.body_shade && !s.body.empty() && s.body_dark > 0.0f; // (On the prop entities.)
        if (!any && !shaped) {
            continue;
        }
        const float cx = caster.transform[12], cy = caster.transform[13], cz = caster.transform[14];
        for (std::size_t r = 0; any && r < instances_.size(); ++r) {
            const Instance& inst = instances_[r];
            // Not on itself (it is in its own depth maps), nor on what is
            // hidden, fading, burning or not yet posed.
            if (r == c || inst.hidden || !inst.posed || !inst.model || inst.skinning.empty() || inst.alpha < 1.0f ||
                inst.burn_start || in_view(r) ||
                (settings.visibility && !settings.visibility->object(inst.leaves, inst.mins, inst.maxs))) {
                continue;
            }
            const float dx = inst.transform[12] - cx, dy = inst.transform[13] - cy, dz = inst.transform[14] - cz;
            if (dx * dx + dy * dy + dz * dz > kReach * kReach) {
                continue;
            }
            // The caster's block, the receiver's model-to-world rows, its bones.
            data.assign(block.begin(), block.end());
            for (std::size_t row = 0; row < 3; ++row) {
                for (std::size_t col = 0; col < 4; ++col) {
                    data.push_back(inst.transform[col * 4 + row]); // Column-major.
                }
            }
            const std::size_t bones = data.size();
            data.resize(bones + inst.skinning.size() * 12);
            for (std::size_t b = 0; b < inst.skinning.size(); ++b) {
                std::memcpy(&data[bones + b * 12], inst.skinning[b].data(), 12 * sizeof(float));
            }
            // Its face and its cloth as they are drawn (shadow.hlsl's row 2).
            if (!inst.flex_deltas.empty()) {
                data[8] = static_cast<float>(data.size() / 4);
                data.insert(data.end(), inst.flex_deltas.begin(), inst.flex_deltas.end());
            }
            if (!inst.cloth_data.empty()) {
                data[9] = static_cast<float>(data.size() / 4);
                data[10] = static_cast<float>(inst.model->cloth_particles);
                data.insert(data.end(), inst.cloth_data.begin(), inst.cloth_data.end());
            }
            if (data.size() * sizeof(float) > rhi::kMaxShaderDataSize) {
                continue;
            }
            if (bound != shadow_skinned_pipeline_.get()) {
                cmd.set_pipeline(*shadow_skinned_pipeline_);
                bound = shadow_skinned_pipeline_.get();
            }
            cmd.set_vertex_buffer(*inst.model->vertices);
            cmd.set_index_buffer(*inst.model->indices);
            cmd.set_shader_data(data.data(), data.size() * sizeof(float));
            cmd.set_bind_group(*s.bind_group);
            ShadowPushConstants pc{};
            std::memcpy(pc.mvp, view_projection.data(), sizeof(pc.mvp));
            pc.params[0] = shadow_mode_ == ShadowMode::Soft ? 0.0f : 1.0f;
            pc.params[1] = static_cast<float>(kShadowSize);
            pc.params[2] = 1.0f;
            cmd.push_constants(&pc, sizeof(pc));
            for (const Mesh& mesh : inst.model->skins[inst.skin]) {
                // Lit, opaque and solid: an alpha-tested card (hair) would
                // darken its cut-away parts, a glowing one keeps its glow.
                const RenderMaterial& m = *mesh.material;
                if (m.translucent || m.alpha_test || m.self_illum || m.unlit || !inst.model->shows(mesh, inst.body)) {
                    continue;
                }
                const auto [first, count] = mesh.range(inst.lod);
                if (count) {
                    cmd.draw_indexed(count, first);
                }
            }
        }
        // The prop entities near it, as they stand now.
        for (const MovingShadowReceiver& r : moving) {
            // The nearest point of its box.
            const float nx = std::clamp(cx, r.mins[0], r.maxs[0]) - cx;
            const float ny = std::clamp(cy, r.mins[1], r.maxs[1]) - cy;
            const float nz = std::clamp(cz, r.mins[2], r.maxs[2]) - cz;
            // Whether the body itself is near enough for its ambient shadow.
            bool beside = shaped;
            for (std::size_t k = 0; k < 3; ++k) {
                beside = beside && s.body_mins[k] - kBodyReach < r.maxs[k] && s.body_maxs[k] + kBodyReach > r.mins[k];
            }
            if ((!beside && (!any || nx * nx + ny * ny + nz * nz > kReach * kReach)) || !r.vertices || !r.indices ||
                (settings.visibility && !settings.visibility->object(r.leaves, r.mins, r.maxs))) {
                continue;
            }
            data.assign(block.begin(), block.end());
            for (std::size_t row = 0; row < 3; ++row) {
                for (std::size_t col = 0; col < 4; ++col) {
                    data.push_back(r.transform[col * 4 + row]); // Column-major.
                }
            }
            const std::size_t capsules = beside ? body_rows(s, data) : 0;
            if (bound != shadow_model_pipeline_.get()) {
                cmd.set_pipeline(*shadow_model_pipeline_);
                bound = shadow_model_pipeline_.get();
            }
            cmd.set_vertex_buffer(*r.vertices);
            cmd.set_index_buffer(*r.indices);
            cmd.set_shader_data(data.data(), data.size() * sizeof(float));
            cmd.set_bind_group(*s.bind_group);
            ShadowPushConstants pc{};
            std::memcpy(pc.mvp, view_projection.data(), sizeof(pc.mvp));
            pc.params[0] = shadow_mode_ == ShadowMode::Soft ? 0.0f : 1.0f;
            pc.params[1] = static_cast<float>(kShadowSize);
            pc.params[2] = 1.0f;
            pc.params[3] = static_cast<float>(capsules);
            cmd.push_constants(&pc, sizeof(pc));
            for (const auto& [first, count] : r.ranges) {
                cmd.draw_indexed(count, first);
            }
        }
    }
}

void CharacterRenderer::collect_translucent(const formats::BspDrawOrder& order, const CharacterDrawSettings& settings,
                                            std::uint32_t source, std::vector<TranslucentItem>& out) const {
    for (std::size_t i = 0; i < instances_.size(); ++i) {
        const Instance& inst = instances_[i];
        if (inst.hidden || inst.shadow_only || !(inst.has_translucent || inst.overlay || inst.forced || inst.alpha < 1.0f ||
                                              (inst.trail > 0 && inst.past.size() > 1)) ||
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

void CharacterRenderer::begin_translucent(const std::array<float, 16>& view_projection,
                                          const CharacterDrawSettings& settings) {
    pass_view_projection_ = view_projection;
    pass_settings_ = settings;
}

void CharacterRenderer::draw_translucent_item(rhi::CommandList& cmd, std::uint32_t index) {
    if (index < instances_.size()) {
        if (instances_[index].burn_start) {
            return; // Render fx 27 draws it whole in BurnPeel, opaque (draw_instance).
        }
        draw_trail(cmd, instances_[index]);
        const Instance& inst = instances_[index];
        // Fading: the whole body here, under what goes over it (draw_instance's fade_pass).
        const bool fading = inst.alpha < 1.0f;
        if (fading) {
            draw_instance(cmd, pass_view_projection_, pass_settings_, inst, true);
        }
        // A highlight goes over the body, under its own translucent parts.
        if (inst.overlay) {
            // The blend is Source's mod2x (twice the product): half the colour multiplies by it.
            const Overlay& o = *inst.overlay;
            const std::array<float, 4> multiply{o.multiply[0] * 0.5f, o.multiply[1] * 0.5f, o.multiply[2] * 0.5f, 1.0f};
            draw_instance(cmd, pass_view_projection_, pass_settings_, inst, false, false, &multiply,
                          overlay_modulate_.get());
            if (o.sheen != std::array<float, 3>{0, 0, 0}) {
                const std::array<float, 4> sheen{o.sheen[0], o.sheen[1], o.sheen[2], 0.0f};
                draw_instance(cmd, pass_view_projection_, pass_settings_, inst, false, false, &sheen,
                              pipelines_[2][0].get());
            }
        }
        // A forced material over all of it (a translucent one blends).
        if (inst.forced) {
            draw_instance(cmd, pass_view_projection_, pass_settings_, inst, inst.forced->translucent, false, nullptr,
                          nullptr, inst.forced);
        }
        if (inst.has_translucent && !fading) {
            draw_instance(cmd, pass_view_projection_, pass_settings_, inst, true);
        }
    }
}

} // namespace openbl::render
