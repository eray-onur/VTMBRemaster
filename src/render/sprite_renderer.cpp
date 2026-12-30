#include "openbl/render/sprite_renderer.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/render/glow.hpp"

#include "openbl_sprite_ps.h"
#include "openbl_sprite_soft_ps.h"
#include "openbl_sprite_soft_vs.h"
#include "openbl_sprite_vs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <sstream>

namespace openbl::render {

namespace {

struct PushConstants {
    float view_projection[16];
    float center[4]; // w: 1 additive, 0 alpha-blended.
    float right[4];  // w: origin u.
    float up[4];     // w: origin v.
    float color[4];  // rgb render colour, a amount.
};
static_assert(sizeof(PushConstants) == 128);

// Glows do not dim with distance in Bloodlines: its glow function works the
// Half-Life 19000 / distance^2 out and hands it to the engine's blend, which
// the sprite's own colours never read. Its other half is live: rendermode 3
// is sized by distance unless renderfx is 14 (render/glow.hpp).

// Set in a TranslucentItem's index: a glow outside the view's PVS, listed for
// its brightness to go down and not to be drawn (collect_translucent).
constexpr std::uint32_t kUnseen = 0x80000000u;

std::string value(const formats::BspEntity& e, const char* key) {
    const auto it = e.find(key);
    return it == e.end() ? std::string() : it->second;
}

std::array<float, 3> vec3(const std::string& s) {
    std::array<float, 3> v{};
    std::istringstream(s) >> v[0] >> v[1] >> v[2];
    return v;
}

using V3 = std::array<float, 3>;
V3 scale(const V3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
V3 normalize(const V3& a) {
    const float len = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    return len > 1e-6f ? scale(a, 1.0f / len) : a;
}

// Source angles (pitch, yaw, roll in degrees) to right and up vectors.
void angle_vectors(const V3& angles, V3& right, V3& up) {
    constexpr float kRad = 3.14159265f / 180.0f;
    const float sp = std::sin(angles[0] * kRad), cp = std::cos(angles[0] * kRad);
    const float sy = std::sin(angles[1] * kRad), cy = std::cos(angles[1] * kRad);
    const float sr = std::sin(angles[2] * kRad), cr = std::cos(angles[2] * kRad);
    right = {-sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp};
    up = {cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp};
}

} // namespace

SpriteRenderer::SpriteRenderer(rhi::Device& device, MaterialSystem& materials, const formats::BspFile& bsp,
                               const std::vector<std::string>& shown)
    : device_(device), bsp_(bsp), materials_(materials) {
    std::optional<std::uint16_t> sky_area;
    for (const auto& e : bsp.entities) {
        if (value(e, "classname") == "sky_camera") {
            const auto o = vec3(value(e, "origin"));
            sky_area = bsp.leafs[bsp.leaf_at({o[0], o[1], o[2]})].area;
        }
    }
    for (const auto& e : bsp.entities) {
        if (value(e, "classname") != "env_sprite") {
            continue;
        }
        const bool named = std::find(shown.begin(), shown.end(), value(e, "targetname")) != shown.end();
        const int flags = std::atoi(value(e, "spawnflags").c_str());
        // Off until a script switches it on: one with a name and "Start
        // on" unset. One without a name is on whatever its flags
        // (vampire.dll's CSprite::Spawn, 0x1042e635).
        const bool off = !named && ((!(flags & 1) && !value(e, "targetname").empty()) || value(e, "StartHidden") == "1");
        stats_.off += off;
        // "materials/sprites/glowa.vmt" (or an old-style "sprites/x.spr") -> material "sprites/glowa".
        std::string name = formats::normalize_game_path(value(e, "model"));
        if (name.starts_with("materials/")) {
            name = name.substr(10);
        }
        if (const auto dot = name.rfind('.'); dot != std::string::npos) {
            name = name.substr(0, dot);
        }
        const RenderMaterial& m = materials.material(name);
        if (m.missing || m.skip) {
            ++stats_.missing_materials;
            continue;
        }
        Sprite s;
        s.material = &m;
        s.origin = vec3(value(e, "origin"));
        s.angles = vec3(value(e, "angles"));
        const auto c = vec3(value(e, "rendercolor"));
        s.color = {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f};
        if (value(e, "rendercolor").empty()) {
            s.color = {1, 1, 1};
        }
        const std::string amt = value(e, "renderamt");
        s.amount = amt.empty() ? 1.0f : std::clamp(static_cast<float>(std::atof(amt.c_str())) / 255.0f, 0.0f, 1.0f);
        s.mode = std::atoi(value(e, "rendermode").c_str());
        s.fx = std::atoi(value(e, "renderfx").c_str());
        const std::string sc = value(e, "scale");
        s.scale = sc.empty() ? 1.0f : static_cast<float>(std::atof(sc.c_str()));
        const std::string fr = value(e, "framerate");
        s.framerate = fr.empty() ? 10.0f : static_cast<float>(std::atof(fr.c_str()));
        s.skybox = sky_area && bsp.leafs[bsp.leaf_at({s.origin[0], s.origin[1], s.origin[2]})].area == *sky_area;
        // Its bounds, for the drawing order: half the picture's larger side around the origin.
        const float r = 0.5f * static_cast<float>(std::max(m.base->desc().width, m.base->desc().height)) * s.scale;
        s.leaves = formats::leaves_in_box(bsp, {s.origin[0] - r, s.origin[1] - r, s.origin[2] - r},
                                          {s.origin[0] + r, s.origin[1] + r, s.origin[2] + r});
        s.radius = std::hypot(static_cast<float>(m.base->desc().width), static_cast<float>(m.base->desc().height)) * s.scale;
        s.once = (flags & 2) != 0;
        s.phase = static_cast<float>(&e - bsp.entities.data()) * 363.0f; // Pulses desynchronised per entity.
        s.entity = static_cast<std::int32_t>(&e - bsp.entities.data());
        s.hidden = off;
        s.map_color = s.color;
        s.map_amount = s.amount;
        sprites_.push_back(s);
    }
    stats_.sprites = static_cast<std::size_t>(
        std::count_if(sprites_.begin(), sprites_.end(), [](const Sprite& s) { return !s.hidden; }));

    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_sprite_vs;
    pd.pixel.spirv = openbl_sprite_ps;
    pd.vertex_stride = 3 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Premultiplied;
    pipeline_ = device.create_pipeline(pd);
    pd.vertex.spirv = openbl_sprite_soft_vs;
    pd.pixel.spirv = openbl_sprite_soft_ps;
    pd.vertex_entry = "vs_soft";
    pd.pixel_entry = "ps_soft";
    pd.texture_count = 2;
    soft_pipeline_ = device.create_pipeline(pd);
    rhi::SamplerDesc sd;
    sd.address = rhi::AddressMode::Clamp;
    sampler_ = device.create_sampler(sd);

    const float corners[] = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0};
    const std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
    corners_ = device.create_buffer({sizeof(corners), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(corners)));
    indices_ = device.create_buffer({sizeof(indices), rhi::BufferUsage::Index}, std::as_bytes(std::span(indices)));
}

SpriteRenderer::~SpriteRenderer() = default;

const rhi::BindGroup& SpriteRenderer::bind_group(const rhi::Texture* texture) {
    if (pass_.options.depth) {
        auto& g = soft_groups_[texture];
        if (!g) {
            const rhi::Texture* textures[] = {texture, pass_.options.depth};
            g = device_.create_bind_group(*soft_pipeline_, *sampler_, textures);
        }
        return *g;
    }
    auto& g = bind_groups_[texture];
    if (!g) {
        const rhi::Texture* textures[] = {texture};
        g = device_.create_bind_group(*pipeline_, *sampler_, textures);
    }
    return *g;
}

float SpriteRenderer::glow_level(Sprite& s, float distance, bool unseen) {
    // The share of the original's proxy the world leaves in sight
    // (render/glow.hpp). Props don't hide it, even a lamp globe round the
    // glow: OpenBL traces through the map's brushes and displacements alone
    // (and the original draws the proxy 12 to 16 units nearer the eye). The
    // glow is depth-tested like any sprite, so the globe still covers the
    // middle of it.
    const auto& view = pass_.view;
    const auto points = glow_proxy_points(pass_.eye, s.origin, {view[0], view[4], view[8]}, {view[1], view[5], view[9]},
                                          glow_proxy_radius(s.mode, distance));
    // The player's view traces through the brushes (set_sight), which costs
    // some microseconds a line across a hub: so only when the eye has moved
    // (render::glow_sight_kept), for kSightBudget glows a frame, and only
    // the lines the map's solid leaves let through, a test that is cheap.
    // Other views (a reflection, a monitor) have the leaves' answer alone.
    const bool traced = pass_.options.eased && blocked_;
    float share = 0.0f;
    if (unseen) {
        share = 0.0f;
    } else if (traced && s.sight_traced && glow_sight_kept(pass_.eye, s.sight_from, distance)) {
        share = s.sight_share;
    } else {
        const bool whole = traced && sight_budget_ > 0;
        std::size_t seen = 0;
        for (const GlowProxyPoint& p : points) {
            if (!p.ahead || bsp_.segment_blocked({pass_.eye[0], pass_.eye[1], pass_.eye[2]},
                                                 {p.point[0], p.point[1], p.point[2]})) {
                continue;
            }
            seen += !(whole && blocked_(pass_.eye, p.point));
        }
        share = static_cast<float>(seen) / static_cast<float>(kGlowProxyPoints);
        if (whole) {
            --sight_budget_;
            s.sight_share = share;
            s.sight_from = pass_.eye;
            s.sight_traced = true;
        } else if (traced && s.sight_traced) {
            share = std::min(share, s.sight_share); // Over the budget: no more than it had.
        }
    }
    if (!pass_.options.eased) {
        return share;
    }
    if (s.glow_pass != eased_pass_) {
        // In the view in the pass before this one, seen or hidden by the
        // world: on its way to the share. Not in it then (the view has
        // turned to it, or it never was): the share at once, which is
        // OpenBL's; the original brings a glow up from nothing whenever it
        // is drawn again. Switched on since: up from nothing, as in the original.
        if (s.glow_from_dark) {
            s.glow_level = glow_eased(0.0f, share, eased_step_);
        } else if (s.glow_pass != 0 && s.glow_pass + 1 == eased_pass_) {
            s.glow_level = glow_eased(s.glow_level, share, eased_step_);
        } else {
            s.glow_level = share;
        }
        s.glow_pass = eased_pass_;
        s.glow_from_dark = false;
    }
    return s.glow_level;
}

void SpriteRenderer::set_entity_states(const std::vector<EntityState>& states) {
    for (Sprite& s : sprites_) {
        const EntityState* state = s.entity >= 0 && static_cast<std::size_t>(s.entity) < states.size()
                                       ? &states[static_cast<std::size_t>(s.entity)]
                                       : nullptr;
        const bool hidden = state && state->hidden;
        s.glow_from_dark = s.glow_from_dark || (states_set_ && s.hidden && !hidden);
        s.restart = s.restart || (states_set_ && s.hidden && !hidden);
        s.hidden = hidden;
        // The Color and Alpha inputs' (the map's again when a load takes them back).
        s.color = state && state->tint ? std::array<float, 3>{(*state->tint)[0], (*state->tint)[1], (*state->tint)[2]}
                                       : s.map_color;
        s.amount = state && state->tint ? (*state->tint)[3] : s.map_amount;
    }
    states_set_ = true;
}

void SpriteRenderer::collect_translucent(const formats::BspDrawOrder& order, const std::array<float, 3>& eye,
                                         bool skybox, std::uint32_t source, std::vector<TranslucentItem>& out,
                                         const formats::ViewVisibility* visibility, bool eased) const {
    for (std::size_t i = 0; i < sprites_.size(); ++i) {
        const Sprite& s = sprites_[i];
        if (s.hidden || s.skybox != skybox) {
            continue;
        }
        const bool unseen = visibility && !visibility->any_leaf(s.leaves);
        if (unseen && !(eased && is_glow(s.mode))) {
            continue;
        }
        TranslucentItem item;
        const float dx = s.origin[0] - eye[0], dy = s.origin[1] - eye[1], dz = s.origin[2] - eye[2];
        item.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        item.middle = s.origin;
        if (visibility) {
            // Outside the view's sides: not drawn, and a glow's sight lines not traced.
            const float r = s.radius * glow_size(s.mode, s.fx, item.distance);
            if (!visibility->box({s.origin[0] - r, s.origin[1] - r, s.origin[2] - r},
                                 {s.origin[0] + r, s.origin[1] + r, s.origin[2] + r})) {
                continue;
            }
        }
        item.slot = order.nearest_slot(s.leaves);
        item.source = source;
        item.index = static_cast<std::uint32_t>(i) | (unseen ? kUnseen : 0u);
        out.push_back(item);
    }
}

void SpriteRenderer::begin_translucent(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                       const std::array<float, 16>& view, const std::array<float, 3>& eye, float time,
                                       const Fog& fog, bool skybox, float world_scale, const SpritePass& options) {
    pass_.options = options;
    if (options.depth && options.depth != soft_depth_) {
        soft_groups_.clear(); // Made for another depth (the view's size changed).
        soft_depth_ = options.depth;
    }
    if (options.eased && (eased_pass_ == 0 || time != eased_time_)) {
        // A step back (a load) or a long one: every glow at its share at once.
        const float step = time - eased_time_;
        const bool follows = eased_pass_ != 0 && step > 0.0f && step < 1.0f;
        eased_step_ = follows ? step : 0.0f;
        eased_pass_ += follows ? 1 : 2;
        eased_time_ = time;
        sight_budget_ = kSightBudget;
    }
    pass_.view_projection = view_projection;
    pass_.view = view;
    pass_.eye = eye;
    pass_.time = time;
    pass_.skybox = skybox;
    pass_.world_scale = world_scale;
    const auto fog_rows = fog.rows();
    cmd.set_pipeline(options.depth ? *soft_pipeline_ : *pipeline_);
    pass_.data = cmd.set_shader_data(fog_rows.data(), sizeof(fog_rows));
    pass_.bound = false;
}

void SpriteRenderer::draw_translucent_item(rhi::CommandList& cmd, std::uint32_t index, bool rebind) {
    if (rebind) {
        pass_.bound = false; // Even if this sprite turns out not to be drawn.
    }
    const bool unseen = (index & kUnseen) != 0;
    index &= ~kUnseen;
    if (index >= sprites_.size()) {
        return;
    }
    Sprite& s = sprites_[index];
    const auto& view = pass_.view;
    const auto& eye = pass_.eye;
    const float time = pass_.time;
    // Camera axes in world space: the rows of the view rotation.
    const V3 cam_right{view[0], view[4], view[8]};
    const V3 cam_up{view[1], view[5], view[9]};
    const RenderMaterial& m = *s.material;
    const bool glow = is_glow(s.mode);
    float amount = s.amount;
    if (s.fx == kRenderFxPulseFast) {
        amount = std::clamp(amount + 16.0f / 255.0f * std::sin(time * 8.0f + s.phase), 0.0f, 1.0f);
    }
    // Material proxies that depend on this sprite's place relative to the
    // camera (PlayerProximity light cones, LampBeam, LampHalo) set $alpha.
    const V3 to_sprite{s.origin[0] - eye[0], s.origin[1] - eye[1], s.origin[2] - eye[2]};
    const float distance = std::sqrt(to_sprite[0] * to_sprite[0] + to_sprite[1] * to_sprite[1] + to_sprite[2] * to_sprite[2]);
    if (unseen) {
        glow_level(s, distance, true);
        return;
    }
    formats::ProxyContext context;
    context.time = time;
    context.player_distance = distance * pass_.world_scale;
    context.view_direction_z = distance > 0.0f ? to_sprite[2] / distance : 0.0f;
    amount *= materials_.entity_alpha(m, context);
    if (glow) {
        amount *= glow_level(s, distance, false);
    }
    if (amount <= 0.0f) {
        return;
    }
    const bool additive = glow || s.mode == kRenderTransAdd || m.additive;
    // The picture. A plain sprite's frames are stepped by its entity, from
    // when it was turned on; OpenBL's blended flames show the next frame
    // over it as well. A material that steps its own frames (an
    // AnimatedTexture proxy: the police lights, the lightning) is stepped
    // at the entity's frame rate by the map's clock, as OpenBL had it.
    const rhi::Texture* texture = m.base;
    const rhi::Texture* next = nullptr;
    float next_share = 0.0f;
    if (s.restart) {
        s.started = time;
        s.restart = false;
    }
    if (!m.base_frames.empty() && m.entity_frames) {
        const bool blended = pass_.options.blended && additive && !s.once;
        const SpriteFrames frames = sprite_frames(time - s.started, s.framerate, m.base_frames.size(), s.once, blended);
        texture = m.base_frames[frames.first];
        if (frames.share > 0.0f) {
            next = m.base_frames[frames.second];
            next_share = frames.share;
        }
    } else if (!m.base_frames.empty()) {
        const auto frame = static_cast<std::size_t>(std::max(0.0f, time * s.framerate));
        texture = m.base_frames[frame % m.base_frames.size()];
    }
    // A rendermode 3 glow keeps one size on the screen unless its renderfx is 14.
    const float size = s.scale * glow_size(s.mode, s.fx, distance);
    const float width = static_cast<float>(texture->desc().width) * size;
    const float height = static_cast<float>(texture->desc().height) * size;
    V3 right = cam_right, up = cam_up;
    switch (m.sprite_orientation) {
    case RenderMaterial::SpriteOrientation::ParallelUpright: {
        // Upright, turned about z to face the camera.
        up = {0, 0, 1};
        right = normalize(V3{cam_right[0], cam_right[1], 0.0f});
        break;
    }
    case RenderMaterial::SpriteOrientation::Oriented:
        angle_vectors(s.angles, right, up);
        break;
    case RenderMaterial::SpriteOrientation::ViewParallelOriented: {
        const float roll = s.angles[2] * 3.14159265f / 180.0f;
        const float c = std::cos(roll), sn = std::sin(roll);
        right = {cam_right[0] * c + cam_up[0] * sn, cam_right[1] * c + cam_up[1] * sn, cam_right[2] * c + cam_up[2] * sn};
        up = {cam_up[0] * c - cam_right[0] * sn, cam_up[1] * c - cam_right[1] * sn, cam_up[2] * c - cam_right[2] * sn};
        break;
    }
    case RenderMaterial::SpriteOrientation::ViewParallel:
        break;
    }
    const V3 r = scale(right, width), u = scale(up, height);
    PushConstants pc{};
    std::memcpy(pc.view_projection, pass_.view_projection.data(), sizeof(pc.view_projection));
    pc.center[0] = s.origin[0];
    pc.center[1] = s.origin[1];
    pc.center[2] = s.origin[2];
    pc.center[3] = additive ? 1.0f : 0.0f;
    std::copy(r.begin(), r.end(), pc.right);
    pc.right[3] = m.sprite_origin[0];
    std::copy(u.begin(), u.end(), pc.up);
    pc.up[3] = m.sprite_origin[1];
    std::copy(s.color.begin(), s.color.end(), pc.color);
    pc.color[3] = amount * (1.0f - next_share);

    if (!pass_.bound) {
        cmd.set_pipeline(pass_.options.depth ? *soft_pipeline_ : *pipeline_);
        cmd.set_vertex_buffer(*corners_);
        cmd.set_index_buffer(*indices_);
        cmd.bind_shader_data(pass_.data);
        pass_.bound = true;
    }
    cmd.set_bind_group(bind_group(texture));
    cmd.push_constants(&pc, sizeof(pc));
    cmd.draw_indexed(6);
    if (next) {
        pc.color[3] = amount * next_share;
        cmd.set_bind_group(bind_group(next));
        cmd.push_constants(&pc, sizeof(pc));
        cmd.draw_indexed(6);
    }
}

} // namespace openbl::render
