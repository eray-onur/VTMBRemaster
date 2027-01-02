#include "openbl/render/particle_renderer.hpp"

#include "openbl/core/jobs.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/image_read.hpp"

#include "openbl_particle_ps.h"
#include "openbl_particle_refract_ps.h"
#include "openbl_particle_soft_ps.h"
#include "openbl_particle_soft_vs.h"
#include "openbl_particle_vs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <sstream>

namespace openbl::render {

namespace {

// The effect this thread is stepping in update(), whose decals wait for the
// others (none: put on at once).
constexpr std::size_t kNoEmitter = static_cast<std::size_t>(-1);
thread_local std::size_t t_decals_of = kNoEmitter;
struct DecalsOf {
    explicit DecalsOf(std::size_t emitter) { t_decals_of = emitter; }
    ~DecalsOf() { t_decals_of = kNoEmitter; }
    DecalsOf(const DecalsOf&) = delete;
    DecalsOf& operator=(const DecalsOf&) = delete;
};

// Particles per draw: 4 float4 each, within the shader-data limit.
constexpr std::size_t kFloatsPerParticle = 20; // particle.hlsl's kStride x 4.
constexpr std::size_t kMaxPerDraw = rhi::kMaxShaderDataSize / (kFloatsPerParticle * sizeof(float));

struct PushConstants {
    float view_projection[16];
    float right[4]; // w: fog start.
    float up[4];    // w: fog end.
    float eye[4];
    float fog[4];   // rgb: fog colour, a: enabled.
};
static_assert(sizeof(PushConstants) == 128);

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string value(const formats::BspEntity& e, const char* key) {
    const auto it = e.find(key);
    return it == e.end() ? std::string() : it->second;
}

} // namespace

ParticleRenderer::ParticleRenderer(rhi::Device& device, const AssetSource& assets, const formats::BspFile& bsp,
                                   const std::vector<std::string>& shown)
    : device_(device), assets_(assets), bsp_(&bsp), library_([&assets](const std::string& path) -> std::optional<std::string> {
          auto data = assets.read(path);
          if (!data) {
              return std::nullopt;
          }
          return std::string(reinterpret_cast<const char*>(data->data()), data->size());
      }) {
    std::uint32_t seed = 1;
    for (const auto& e : bsp.entities) {
        if (value(e, "classname") == "sky_camera") {
            formats::Vec3 o{};
            std::istringstream(value(e, "origin")) >> o[0] >> o[1] >> o[2];
            sky_area_ = bsp.leafs[bsp.leaf_at(o)].area;
            sky_origin_ = {o[0], o[1], o[2]};
            if (const std::string scale = value(e, "scale"); !scale.empty()) {
                sky_scale_ = std::max(static_cast<float>(std::atof(scale.c_str())), 1.0f);
            }
        }
    }
    // Particles collide with lightmapped world faces (not displacements yet).
    world_.trace = [&bsp](const particles::Vec3& from, const particles::Vec3& to) -> std::optional<particles::ParticleHit> {
        const auto hit = bsp.trace_lightmap(from, to);
        if (!hit) {
            return std::nullopt;
        }
        const formats::BspFace& face = bsp.faces[hit->face];
        // Its front: the face's own plane faces out of its front; `side` tells only how it lies against its node's plane (docs/formats/maps.md).
        const formats::Vec3& n = bsp.planes[face.plane].normal;
        return particles::ParticleHit{hit->point, {n[0], n[1], n[2]}};
    };
    world_.open_sky = [&bsp](const particles::Vec3& p) {
        bool sky = false;
        return !bsp.trace_lightmap(p, {p[0], p[1], p[2] + 16384.0f}, &sky) && sky;
    };
    // Precipitation lives only in leaves the map compiler marked with
    // contents bit 0x800 (engine.dll 0x200d3f10: 289 of sm_pier_1's 1655
    // leaves); indoors and in solid it ends.
    world_.outdoors = [&bsp](const particles::Vec3& p) {
        return bsp.leafs.empty() || (bsp.leafs[bsp.leaf_at({p[0], p[1], p[2]})].contents & 0x800) != 0;
    };
    for (std::size_t index = 0; index < bsp.entities.size(); ++index) {
        const auto& e = bsp.entities[index];
        const std::string cls = value(e, "classname");
        if (cls != "env_particle" && cls != "func_particle") {
            continue;
        }
        if (!fire_air_ && value(e, "attach_type") == "11" && value(e, "active") != "1") {
            // One a script may start: what a fire's needs, made now and not
            // as it starts.
            fire_air_ = std::make_unique<FireAir>(device_);
        }
        const bool named = std::find(shown.begin(), shown.end(), value(e, "targetname")) != shown.end();
        const bool on = value(e, "active") == "1" && value(e, "StartHidden") != "1";
        if (!named && !on) {
            continue; // Started later by the map's scripts.
        }
        if (on && cls == "env_particle" && !value(e, "parentname").empty()) {
            continue; // Following its parent: the scripts' path's (sim::EnvParticle::from_start).
        }
        Emitter em;
        em.entity = index;
        em.definition = value(e, "particle_definition");
        std::istringstream(value(e, "origin")) >> em.origin[0] >> em.origin[1] >> em.origin[2];
        std::istringstream(value(e, "angles")) >> em.angles[0] >> em.angles[1] >> em.angles[2];
        em.seed = seed++;
        em.skybox = in_skybox(em.origin);
        if (const std::string ramp = value(e, "ramp_scale"); !ramp.empty()) {
            em.placement.rate_scale = static_cast<float>(std::atof(ramp.c_str()));
        }
        if (cls == "func_particle") {
            // The brush's bounds, relative to the entity's origin.
            const std::string model = value(e, "model");
            const std::size_t index =
                model.size() > 1 && model[0] == '*' ? std::strtoul(model.c_str() + 1, nullptr, 10) : 0;
            if (index == 0 || index >= bsp.models.size()) {
                continue;
            }
            const auto& m = bsp.models[index];
            std::array<particles::Vec3, 2> box{};
            for (std::size_t k = 0; k < 3; ++k) {
                box[0][k] = em.origin[k] + m.mins[k];
                box[1][k] = em.origin[k] + m.maxs[k];
            }
            em.placement.volume = box;
            em.placement.volume_rate = particles::volume_rate(box);
        } else if (const std::string type = value(e, "attach_type"); type == "11" || type == "10") {
            em.placement.player_box = type == "10";
            const std::string bounds = value(e, "bounds");
            em.placement.precipitation_bounds =
                bounds.empty() ? 512.0f : static_cast<float>(std::atof(bounds.c_str()));
        }
        em.system = std::make_unique<particles::ParticleSystem>(library_, em.definition, em.origin, em.seed, em.angles);
        if (!em.system->valid()) {
            ++stats_.missing_definitions;
            continue;
        }
        em.system->set_placement(em.placement, &world_);
        stats_.volumes += em.placement.volume.has_value();
        stats_.following += em.placement.precipitation_bounds > 0;
        emitters_.push_back(std::move(em));
    }
    stats_.systems = emitters_.size();
    create_pipeline();
}

ParticleRenderer::ParticleRenderer(rhi::Device& device, const AssetSource& assets)
    : device_(device), assets_(assets), library_([&assets](const std::string& path) -> std::optional<std::string> {
          auto data = assets.read(path);
          if (!data) {
              return std::nullopt;
          }
          return std::string(reinterpret_cast<const char*>(data->data()), data->size());
      }) {
    create_pipeline();
}

bool ParticleRenderer::in_skybox(const particles::Vec3& at) const {
    return bsp_ && sky_area_ && bsp_->leafs[bsp_->leaf_at({at[0], at[1], at[2]})].area == *sky_area_;
}

std::optional<std::size_t> ParticleRenderer::add(const std::string& definition, const particles::Vec3& origin,
                                                 const particles::Vec3& angles) {
    Emitter em;
    em.definition = definition;
    em.origin = origin;
    em.skybox = in_skybox(origin);
    em.angles = angles;
    em.seed = static_cast<std::uint32_t>(emitters_.size() + 1);
    em.system = std::make_unique<particles::ParticleSystem>(library_, em.definition, em.origin, em.seed, em.angles);
    if (!em.system->valid()) {
        ++stats_.missing_definitions;
        return std::nullopt;
    }
    // The map from the start, for its colliding particles: an effect put at
    // a point and never placed again (an impact, a burst) had none, so its
    // drops went through the world, leaving no splash and no stain.
    em.system->set_placement(em.placement, &world_);
    // A slot remove() freed first.
    for (std::size_t i = 0; i < emitters_.size(); ++i) {
        if (emitters_[i].removed) {
            emitters_[i] = std::move(em);
            return i;
        }
    }
    emitters_.push_back(std::move(em));
    stats_.systems = emitters_.size();
    return emitters_.size() - 1;
}

std::string ParticleRenderer::report() const {
    std::map<std::string, std::size_t> by_definition;
    std::size_t live = 0, effects = 0;
    for (const Emitter& em : emitters_) {
        if (em.removed || !em.system) {
            continue;
        }
        const std::size_t n = em.system->particle_count();
        live += n;
        ++effects;
        by_definition[lower(em.definition)] += n;
    }
    std::vector<std::pair<std::size_t, std::string>> most;
    for (const auto& [name, n] : by_definition) {
        most.emplace_back(n, name);
    }
    std::sort(most.rbegin(), most.rend());
    std::string text = "particles: " + std::to_string(live) + " live in " + std::to_string(effects) + " effects";
    for (std::size_t i = 0; i < std::min<std::size_t>(most.size(), 4); ++i) {
        text += (i ? ", " : ": ") + most[i].second + " " + std::to_string(most[i].first);
    }
    return text;
}

void ParticleRenderer::set_view_frame(std::size_t index, const std::optional<ViewFrame>& frame) {
    Emitter& em = emitters_.at(index);
    em.frame = frame;
    em.made_ready = false;
}

void ParticleRenderer::collect_quads(Emitter& em) const {
    if (em.made_ready) {
        return;
    }
    em.made_ready = true;
    em.made.clear();
    em.leaves.clear();
    if (em.hidden) {
        return;
    }
    em.system->collect(em.made);
    em.refracting = std::any_of(em.made.begin(), em.made.end(), [](const auto& q) { return q.normal_map != nullptr; });
    carry_out_of_frame(em);
    if (!bsp_ || em.frame || em.made.empty()) {
        return;
    }
    em.lo = {1e30f, 1e30f, 1e30f};
    em.hi = {-1e30f, -1e30f, -1e30f};
    for (const auto& q : em.made) {
        const float r = 0.5f * std::max(q.width, q.height);
        for (std::size_t k = 0; k < 3; ++k) {
            em.lo[k] = std::min(em.lo[k], q.position[k] - r);
            em.hi[k] = std::max(em.hi[k], q.position[k] + r);
        }
    }
    em.leaves = formats::leaves_in_box(*bsp_, em.lo, em.hi);
}

void ParticleRenderer::carry_out_of_frame(Emitter& em) {
    if (!em.frame) {
        return;
    }
    const ViewFrame& f = *em.frame;
    const auto carry = [&](const particles::Vec3& v, bool point) {
        particles::Vec3 out{};
        for (int k = 0; k < 3; ++k) {
            out[k] = (point ? f.origin[k] : 0.0f) + f.ahead[k] * v[0] + f.left[k] * v[1] + f.up[k] * v[2];
        }
        return out;
    };
    for (particles::ParticleQuad& q : em.made) {
        // The eye is the frame's origin. Drawn nearer than the world anyway,
        // so its offset is done with here.
        q.position = particles::toward_eye(q.position, {0, 0, 0}, q.depth_offset);
        q.depth_offset = 0;
        q.position = carry(q.position, true);
        q.velocity = carry(q.velocity, false);
        if (q.normal != particles::Vec3{}) {
            q.normal = carry(q.normal, false);
        }
        q.width *= f.scale;
        q.height *= f.scale;
    }
}

void ParticleRenderer::remove(std::size_t index) {
    Emitter& em = emitters_.at(index);
    em.definition.clear();
    em.placement = {};
    em.removed = true;
    em.stopped = false;
    em.hidden = false;
    em.frame.reset();
    em.shown = false;
    em.made.clear();
    em.made_ready = false;
    // No definition: an effect with nothing in it, should time restart it.
    em.system = std::make_unique<particles::ParticleSystem>(library_, em.definition, em.origin, em.seed, em.angles);
}

void ParticleRenderer::stop(std::size_t index) {
    Emitter& em = emitters_.at(index);
    em.stopped = true;
    em.system->stop_emitting();
    em.made_ready = false;
}

void ParticleRenderer::set_hidden(std::size_t index, bool hidden) {
    Emitter& em = emitters_.at(index);
    em.hidden = hidden;
    em.made_ready = false;
}

std::optional<std::size_t> ParticleRenderer::map_effect(std::size_t entity) const {
    for (std::size_t i = 0; i < emitters_.size(); ++i) {
        if (emitters_[i].entity == entity && !emitters_[i].removed) {
            return i;
        }
    }
    return std::nullopt;
}

void ParticleRenderer::set_rate_scale(std::size_t index, float scale) {
    Emitter& em = emitters_.at(index);
    if (em.placement.rate_scale != scale) {
        em.placement.rate_scale = scale;
        em.system->set_placement(em.placement, &world_);
    }
}

void ParticleRenderer::place(std::size_t index, const particles::Vec3& origin,
                             const particles::SystemPlacement& placement) {
    Emitter& em = emitters_.at(index);
    em.origin = origin;
    em.skybox = in_skybox(origin);
    em.placement = placement;
    em.system->move_to(origin);
    em.system->set_placement(placement, &world_);
    em.made_ready = false;
}

void ParticleRenderer::create_pipeline() {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_particle_vs;
    pd.pixel.spirv = openbl_particle_ps;
    pd.vertex_stride = 3 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Premultiplied;
    pipeline_ = device_.create_pipeline(pd);
    // Effects drawn in the view: over the world, whatever stands in front.
    pd.depth_test = false;
    view_pipeline_ = device_.create_pipeline(pd);
    // Refracting particles: the sprite, the normal map and the frame behind.
    pd.depth_test = true;
    pd.pixel.spirv = openbl_particle_refract_ps;
    pd.pixel_entry = "ps_refract";
    pd.texture_count = 3;
    refract_pipeline_ = device_.create_pipeline(pd);
    // Soft ones: the sprite and the view's depth.
    pd.vertex.spirv = openbl_particle_soft_vs;
    pd.vertex_entry = "vs_soft";
    pd.pixel.spirv = openbl_particle_soft_ps;
    pd.pixel_entry = "ps_soft";
    pd.texture_count = 2;
    soft_pipeline_ = device_.create_pipeline(pd);
    rhi::SamplerDesc sd;
    sd.address = rhi::AddressMode::Clamp;
    sampler_ = device_.create_sampler(sd);

    // One quad per particle slot: corners (-1,-1), (1,-1), (1,1), (-1,1) and the slot index.
    std::vector<float> corners;
    std::vector<std::uint32_t> indices;
    static constexpr float kCorner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (std::size_t i = 0; i < kMaxPerDraw; ++i) {
        for (const auto& c : kCorner) {
            corners.insert(corners.end(), {c[0], c[1], static_cast<float>(i)});
        }
        const auto b = static_cast<std::uint32_t>(i * 4);
        indices.insert(indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    }
    corners_ = device_.create_buffer({corners.size() * sizeof(float), rhi::BufferUsage::Vertex},
                                    std::as_bytes(std::span(corners)));
    indices_ = device_.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                    std::as_bytes(std::span(indices)));
    const std::uint8_t white[4] = {255, 255, 255, 255};
    const std::span<const std::byte> mip = std::as_bytes(std::span(white));
    white_ = device_.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
}

ParticleRenderer::~ParticleRenderer() = default;

const rhi::Texture* ParticleRenderer::sprite(const std::string& name, bool normal) {
    if (auto it = sprite_by_definition_.find(&name); it != sprite_by_definition_.end()) {
        return it->second;
    }
    const std::string file = lower(name);
    const std::string key = normal ? "normal:" + file : file;
    auto it = sprites_.find(key);
    if (it == sprites_.end()) {
        std::unique_ptr<rhi::Texture> tex;
        if (auto data = assets_.read("particles/" + file + ".tga")) {
            try {
                auto image = formats::decode_tga(*data);
                if (normal) {
                    // As the engine puts a normal map in its signed atlas
                    // (engine.dll 0x200cc239): red and green less 127 as
                    // signed bytes (kept here about 128), blue dropped,
                    // alpha halved (the same share of its range); a pixel
                    // whose blue is 253 or more is no normal at all.
                    for (std::size_t p = 0; p + 3 < image.rgba.size(); p += 4) {
                        std::uint8_t* px = &image.rgba[p];
                        if (px[2] >= 0xfd) {
                            px[0] = px[1] = 128;
                            px[3] = 0;
                        } else {
                            px[0] = static_cast<std::uint8_t>(px[0] + 1);
                            px[1] = static_cast<std::uint8_t>(px[1] + 1);
                        }
                        px[2] = 255;
                    }
                }
                // A full mip chain (2 x 2 box filter on encoded values), as the
                // engine builds: small, distant sprites such as the rain's thin
                // droplet average down instead of sampling their bright core.
                std::vector<std::vector<std::uint8_t>> levels{image.rgba};
                std::uint32_t w = image.width, h = image.height;
                while (w > 1 || h > 1) {
                    const std::uint32_t nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
                    const auto& src = levels.back();
                    std::vector<std::uint8_t> dst(std::size_t{nw} * nh * 4);
                    for (std::uint32_t y = 0; y < nh; ++y) {
                        for (std::uint32_t x = 0; x < nw; ++x) {
                            for (std::uint32_t c = 0; c < 4; ++c) {
                                std::uint32_t sum = 0;
                                for (std::uint32_t k = 0; k < 4; ++k) {
                                    const std::uint32_t sx = std::min(w - 1, x * 2 + (k & 1));
                                    const std::uint32_t sy = std::min(h - 1, y * 2 + (k >> 1));
                                    sum += src[(std::size_t{sy} * w + sx) * 4 + c];
                                }
                                dst[(std::size_t{y} * nw + x) * 4 + c] = static_cast<std::uint8_t>((sum + 2) / 4);
                            }
                        }
                    }
                    levels.push_back(std::move(dst));
                    w = nw;
                    h = nh;
                }
                std::vector<std::span<const std::byte>> mips;
                for (const auto& level : levels) {
                    mips.push_back(std::as_bytes(std::span(level)));
                }
                tex = device_.create_texture({image.width, image.height, static_cast<std::uint32_t>(mips.size()),
                                              rhi::Format::RGBA8_UNorm},
                                             mips);
            } catch (const formats::FormatError& e) {
                std::fprintf(stderr, "particle sprite %s: %s\n", key.c_str(), e.what());
            }
        }
        stats_.missing_sprites += !tex;
        it = sprites_.emplace(key, std::move(tex)).first;
    }
    // A sprite whose picture is missing is no sprite (null): the engine's
    // loader gives none (engine.dll 0x200cc0f0), and a particle without one
    // is left out of what is drawn (0x200cefa8). A missing normal map keeps
    // the flat stand-in.
    const rhi::Texture* resolved = it->second ? it->second.get() : normal ? white_.get() : nullptr;
    sprite_by_definition_.emplace(&name, resolved);
    return resolved;
}

void ParticleRenderer::update(float time, const std::array<float, 3>& eye) {
    if (time < time_) {
        for (Emitter& em : emitters_) {
            em.system = std::make_unique<particles::ParticleSystem>(library_, em.definition, em.origin, em.seed, em.angles);
            em.system->set_placement(em.placement, &world_);
            if (em.stopped) {
                em.system->stop_emitting();
            }
        }
        time_ = 0;
    }
    // Each effect steps on its own (its own particles and random numbers;
    // the map it collides with is only read), on the workers.
    const float dt = time - time_;
    if (decal_handler_) {
        pending_decals_.resize(emitters_.size());
    }
    core::JobPool::shared().parallel_for(emitters_.size(), [&](std::size_t i) {
        const DecalsOf of(i);
        Emitter& em = emitters_[i];
        em.system->set_viewer(eye);
        em.system->advance(dt);
        em.made_ready = false;
        collect_quads(em); // Here, on the workers, and not as the first view is drawn.
    });
    update_fire_air(eye, dt);
    if (decal_handler_) {
        for (std::vector<PendingDecal>& decals : pending_decals_) {
            for (const PendingDecal& d : decals) {
                decal_handler_(d.material, d.point, d.normal);
            }
            decals.clear();
        }
    }
    time_ = time;
}

void ParticleRenderer::set_decal_handler(
    std::function<void(const std::string&, const particles::Vec3&, const particles::Vec3&)> handler) {
    decal_handler_ = std::move(handler);
    if (!decal_handler_) {
        world_.decal = nullptr;
        return;
    }
    world_.decal = [this](const std::string& material, const particles::Vec3& point, const particles::Vec3& normal) {
        if (t_decals_of != kNoEmitter) {
            pending_decals_[t_decals_of].push_back({material, point, normal});
        } else {
            decal_handler_(material, point, normal);
        }
    };
}

void ParticleRenderer::collect_translucent(const formats::BspDrawOrder& order, const std::array<float, 3>& eye,
                                           bool skybox, std::uint32_t source, std::vector<TranslucentItem>& out,
                                           const formats::ViewVisibility* visibility) {
    for (std::size_t i = 0; i < emitters_.size(); ++i) {
        Emitter& em = emitters_[i];
        em.shown = false;
        if ((em.skybox && !em.frame) != skybox) { // (A view frame's places are not the map's.)
            continue;
        }
        collect_quads(em);
        if (em.air > 0.0f) {
            // All round the player, seen from indoors too: over everything
            // else that is seen through, but what is drawn in the view.
            TranslucentItem item;
            item.slot = std::numeric_limits<std::uint32_t>::max();
            item.distance = 1.0f;
            item.source = source;
            item.index = static_cast<std::uint32_t>(i);
            out.push_back(item);
            em.shown = true;
            continue;
        }
        if (em.made.empty()) {
            continue;
        }
        // Drawn in the view: in front of everything, as the original draws
        // the view model's space after the world (never culled, the nearest
        // slot, and no depth test: draw_translucent_item).
        if (em.frame) {
            TranslucentItem item;
            item.slot = std::numeric_limits<std::uint32_t>::max();
            item.distance = 0.0f;
            item.source = source;
            item.index = static_cast<std::uint32_t>(i);
            out.push_back(item);
            em.shown = true;
            continue;
        }
        if (visibility && !visibility->object(em.leaves, em.lo, em.hi)) {
            continue;
        }
        em.shown = true;
        TranslucentItem item;
        item.slot = order.nearest_slot(em.leaves);
        // Effects around the viewer (rain) are nearest of all.
        const float dx = em.origin[0] - eye[0], dy = em.origin[1] - eye[1], dz = em.origin[2] - eye[2];
        item.distance = em.placement.precipitation_bounds > 0 ? 0.0f : std::sqrt(dx * dx + dy * dy + dz * dz);
        if (em.placement.precipitation_bounds <= 0) {
            item.middle = {em.origin[0], em.origin[1], em.origin[2]};
        }
        item.source = source;
        item.index = static_cast<std::uint32_t>(i);
        out.push_back(item);
    }
}

void ParticleRenderer::collect_translucent(const std::array<float, 3>& eye, std::uint32_t source,
                                           std::vector<TranslucentItem>& out) {
    for (std::size_t i = 0; i < emitters_.size(); ++i) {
        Emitter& em = emitters_[i];
        collect_quads(em);
        em.shown = !em.made.empty();
        if (!em.shown) {
            continue;
        }
        TranslucentItem item;
        const float dx = em.origin[0] - eye[0], dy = em.origin[1] - eye[1], dz = em.origin[2] - eye[2];
        item.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        item.source = source;
        item.index = static_cast<std::uint32_t>(i);
        out.push_back(item);
    }
}

void ParticleRenderer::begin_translucent(const std::array<float, 16>& view_projection,
                                         const std::array<float, 3>& right, const std::array<float, 3>& up,
                                         const std::array<float, 3>& eye, const Fog& fog, const rhi::Texture* depth) {
    pass_depth_ = depth;
    if (depth && depth != soft_depth_) {
        // Another target (the window's size changed): the groups made for the last are of no use.
        soft_groups_.clear();
        soft_depth_ = depth;
    }
    pass_view_projection_ = view_projection;
    pass_right_ = right;
    pass_up_ = up;
    pass_eye_ = eye;
    pass_fog_ = fog;
}

float ParticleRenderer::water_under(const particles::Vec3& at, float reach) const {
    constexpr float kNone = -1e9f;
    if (!bsp_ || bsp_->leafs.empty() || bsp_->nodes.empty() || bsp_->leaf_water.empty()) {
        return kNone;
    }
    for (const float down : {0.0f, 0.5f, 1.0f}) {
        const formats::BspLeaf& leaf = bsp_->leafs[bsp_->leaf_at({at[0], at[1], at[2] - down * reach})];
        if (leaf.water_data >= 0 && static_cast<std::size_t>(leaf.water_data) < bsp_->leaf_water.size()) {
            const float z = bsp_->leaf_water[static_cast<std::size_t>(leaf.water_data)].surface_z;
            // From under the water its surface is no floor.
            return pass_eye_[2] > z ? z : kNone;
        }
    }
    return kNone;
}

float ParticleRenderer::soft_stretch(float width, float height) {
    // A quarter of its size: a flame near a wall keeps nearly all of itself,
    // a cloud of steam sinks in over a foot or two.
    return std::min(0.25f * std::max(std::fabs(width), std::fabs(height)), 32.0f);
}

float ParticleRenderer::filled(const std::string& name) {
    const std::string file = lower(name);
    const auto [it, fresh] = filled_.emplace(file, 1.0f);
    if (fresh) {
        if (const auto data = assets_.read("particles/" + file + ".tga")) {
            try {
                const auto image = formats::decode_tga(*data);
                double sum = 0;
                for (std::size_t p = 3; p < image.rgba.size(); p += 4) {
                    sum += image.rgba[p];
                }
                it->second = static_cast<float>(sum / 255.0 / std::max<std::size_t>(image.rgba.size() / 4, 1));
            } catch (const formats::FormatError&) { // (sprite() says so.)
            }
        }
    }
    return it->second;
}

void ParticleRenderer::update_fire_air(const std::array<float, 3>& eye, float dt) {
    const float out = !world_.outdoors || world_.outdoors(eye) ? 1.0f : 0.0f;
    outdoors_ = outdoors_ < 0.0f || dt <= 0.0f ? (outdoors_ < 0.0f ? out : outdoors_)
                                               : outdoors_ + (out - outdoors_) * std::min(dt * 2.0f, 1.0f);
    bool any = false;
    for (Emitter& em : emitters_) {
        if (em.removed || em.placement.precipitation_bounds <= 0 || em.placement.player_box || em.frame || em.skybox) {
            em.air = 0.0f;
            continue;
        }
        if (!em.burning_air) {
            em.burning_air = std::any_of(em.made.begin(), em.made.end(), [&](const particles::ParticleQuad& q) {
                return q.sprite && !q.normal_map &&
                       fire_picture(q.width, q.height, filled(*q.sprite)) == FirePicture::Smoke;
            });
        }
        if (em.burning_air) {
            const float wanted = em.hidden || em.stopped ? 0.0f : 1.0f;
            em.air += std::clamp(wanted - em.air, -dt * 0.4f, dt * 0.4f);
            any = any || em.air > 0.0f;
        }
    }
    if (any) {
        gather_blazes(eye);
        air_frame_.drift.update(eye, dt, air_frame_.blazes,
                                [&](const particles::Vec3& p) { return world_.outdoors && !world_.outdoors(p); });
    } else {
        air_frame_.drift.clear();
    }
}

void ParticleRenderer::gather_blazes(const std::array<float, 3>& eye) {
    std::vector<Blaze>& blazes = air_frame_.blazes;
    blazes.clear();
    // What burns: the map's fires that are lit now, in the 3D skybox at the
    // size and the place they stand for.
    for (const Emitter& fire : emitters_) {
        if (fire.removed || fire.hidden || fire.stopped || fire.made.empty() || fire.frame ||
            fire.placement.precipitation_bounds > 0 || lower(fire.definition).find("fire") == std::string::npos) {
            continue;
        }
        Blaze b;
        const float scale = fire.skybox ? sky_scale_ : 1.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            b.origin[k] = fire.skybox ? (fire.origin[k] - sky_origin_[k]) * scale : fire.origin[k];
        }
        b.size = 130.0f * std::min(scale, 6.0f);
        b.origin[2] += b.size;
        b.strength = fire.skybox ? 0.6f : 1.0f; // (Three stand close together there.)
        blazes.push_back(b);
    }
    const auto distance = [&](const Blaze& b) {
        return std::hypot(b.origin[0] - eye[0], b.origin[1] - eye[1], b.origin[2] - eye[2]);
    };
    std::sort(blazes.begin(), blazes.end(), [&](const Blaze& a, const Blaze& b) { return distance(a) < distance(b); });
}

void ParticleRenderer::draw_fire_air(rhi::CommandList& cmd, const Emitter& em) {
    FireAirFrame& f = air_frame_;
    f.amount = em.air;
    f.time = time_;
    f.begins = FireAir::kIndoors * (1.0f - std::clamp(outdoors_, 0.0f, 1.0f));
    if (!fire_air_) {
        fire_air_ = std::make_unique<FireAir>(device_);
    }
    fire_air_->draw(cmd, pass_view_projection_, pass_eye_, pass_fog_, *pass_depth_, f);
}

void ParticleRenderer::draw_translucent_item(rhi::CommandList& cmd, std::uint32_t index) {
    if (pass_depth_ && index < emitters_.size() && emitters_[index].air > 0.0f) {
        draw_fire_air(cmd, emitters_[index]);
        return;
    }
    draw_quads(cmd, index, nullptr);
}

bool ParticleRenderer::has_refracting() const {
    return std::any_of(emitters_.begin(), emitters_.end(),
                       [](const Emitter& em) { return em.refracting && em.shown; });
}

void ParticleRenderer::draw_refracting(rhi::CommandList& cmd, const rhi::Texture& behind) {
    // Another copy (the window's size changed): the groups made for the last are of no use.
    if (&behind != refract_behind_) {
        refract_groups_.clear();
        refract_behind_ = &behind;
    }
    for (std::size_t i = 0; i < emitters_.size(); ++i) {
        if (emitters_[i].refracting) {
            draw_quads(cmd, static_cast<std::uint32_t>(i), &behind);
        }
    }
}

void ParticleRenderer::draw_quads(rhi::CommandList& cmd, std::uint32_t index, const rhi::Texture* behind) {
    if (index >= emitters_.size() || !emitters_[index].shown) {
        return;
    }
    const auto& quads = emitters_[index].made;
    // The refracting ones wait for draw_refracting.
    const auto mine = [&](const particles::ParticleQuad& q) { return (q.normal_map != nullptr) == (behind != nullptr); };
    // Back to front within the effect, each particle's distance less its
    // Depth_offset (the engine's sort key: its depth along the view less the
    // offset, engine.dll 0x200cf244; a negative offset draws it sooner,
    // behind the rest).
    const auto& eye = pass_eye_;
    auto distance = [&](const particles::ParticleQuad& q) {
        const float dx = q.position[0] - eye[0], dy = q.position[1] - eye[1], dz = q.position[2] - eye[2];
        return std::sqrt(dx * dx + dy * dy + dz * dz) - q.depth_offset;
    };
    order_.clear();
    for (std::size_t i = 0; i < quads.size(); ++i) {
        if (mine(quads[i])) {
            order_.emplace_back(distance(quads[i]), static_cast<std::uint32_t>(i));
        }
    }
    if (order_.empty()) {
        return;
    }
    std::sort(order_.begin(), order_.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    const auto quad = [&](std::size_t place) -> const particles::ParticleQuad& { return quads[order_[place].second]; };

    PushConstants pc{};
    std::memcpy(pc.view_projection, pass_view_projection_.data(), sizeof(pc.view_projection));
    std::copy(pass_right_.begin(), pass_right_.end(), pc.right);
    std::copy(pass_up_.begin(), pass_up_.end(), pc.up);
    std::copy(eye.begin(), eye.end(), pc.eye);
    pc.right[3] = pass_fog_.start;
    pc.up[3] = pass_fog_.end;
    std::copy(pass_fog_.color.begin(), pass_fog_.color.end(), pc.fog);
    pc.fog[3] = pass_fog_.mode();
    pc.eye[3] = pass_fog_.water_z;
    // Neither those drawn in the view nor falling rain fade (OpenBL's soft particles).
    const bool soft = !behind && pass_depth_ && !emitters_[index].frame &&
                      emitters_[index].placement.precipitation_bounds <= 0;
    cmd.set_pipeline(behind ? *refract_pipeline_
                     : emitters_[index].frame ? *view_pipeline_
                     : soft                   ? *soft_pipeline_
                                              : *pipeline_);
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    cmd.push_constants(&pc, sizeof(pc));

    // Consecutive particles with the same sprite share a draw.
    std::size_t start = 0;
    while (start < order_.size()) {
        const rhi::Texture* tex = sprite(*quad(start).sprite);
        if (!tex && !behind) {
            ++start; // Its picture is missing: not drawn, as in the original.
            continue;
        }
        if (!tex) {
            tex = white_.get(); // A refracting one's (the engine has a sprite of its own for these).
        }
        const rhi::Texture* bumps = behind ? sprite(*quad(start).normal_map, true) : nullptr;
        std::size_t end = start;
        data_.clear();
        // Sprites keep their shape: the larger side spans the particle's size
        // (the rain's 5 x 25 droplet is a thin streak, as in the original).
        const float tw = static_cast<float>(tex->desc().width), th = static_cast<float>(tex->desc().height);
        const float aspect_w = tw < th ? tw / th : 1.0f, aspect_h = th < tw ? th / tw : 1.0f;
        const auto picture = [&](const particles::ParticleQuad& q) {
            const rhi::Texture* t = sprite(*q.sprite);
            return t || !behind ? t : white_.get();
        };
        while (end < order_.size() && end - start < kMaxPerDraw && picture(quad(end)) == tex &&
               (!behind || sprite(*quad(end).normal_map, true) == bumps)) {
            const auto& q = quad(end);
            // Orientation: 0 facing the camera, 1 along the motion, 2 flat on a surface.
            const bool flat = q.normal[0] != 0 || q.normal[1] != 0 || q.normal[2] != 0;
            const auto& axis = flat ? q.normal : q.velocity;
            // One lying on a surface does not fade into it.
            const float stretch = soft && !flat ? soft_stretch(q.width, q.height) : 0.0f;
            const particles::Vec3 at = particles::toward_eye(q.position, eye, q.depth_offset);
            const std::array<float, kFloatsPerParticle> record{at[0], at[1], at[2], q.width * aspect_w,
                                       q.height * aspect_h, q.rotation,
                                       flat ? 2.0f : q.align ? 1.0f : 0.0f, q.refract, q.color[0], q.color[1], q.color[2],
                                       q.mask, axis[0], axis[1], axis[2],
                                       stretch,
                                       stretch > 2.0f ? water_under(at, stretch * 3.0f) : -1e9f, 0.0f, 0.0f,
                                       0.0f};
            data_.insert(data_.end(), record.begin(), record.end());
            ++end;
        }
        if (behind) {
            auto& group = refract_groups_[{tex, bumps, behind}];
            if (!group) {
                const rhi::Texture* textures[] = {tex, bumps, behind};
                group = device_.create_bind_group(*refract_pipeline_, *sampler_, textures);
            }
            cmd.set_bind_group(*group);
        } else if (soft) {
            auto& group = soft_groups_[tex];
            if (!group) {
                const rhi::Texture* textures[] = {tex, pass_depth_};
                group = device_.create_bind_group(*soft_pipeline_, *sampler_, textures);
            }
            cmd.set_bind_group(*group);
        } else {
            auto& group = bind_groups_[tex];
            if (!group) {
                const rhi::Texture* textures[] = {tex};
                group = device_.create_bind_group(*pipeline_, *sampler_, textures);
            }
            cmd.set_bind_group(*group);
        }
        cmd.set_shader_data(data_.data(), data_.size() * sizeof(float));
        cmd.draw_indexed(static_cast<std::uint32_t>((end - start) * 6), 0);
        start = end;
    }
}

} // namespace openbl::render
